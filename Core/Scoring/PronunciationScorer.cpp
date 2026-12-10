// The phoneme scorer. A line-by-line port of the reference Python scorer, kept in the
// same order of floating-point operations so the scores match it exactly (the parity
// test compares every number with ==):
//
//   reference phones (espeak) --+
//                               +-- feature-weighted edit distance --> two axes:
//   heard phones (wav2vec2) ----+     phone quality, against a [good, bad] window,
//                                     and recall (phones heard close enough)
//   score = 0.7 * quality + 0.3 * recall, reduced for gross over-production,
//   then coarsened to a 0..5 bucket with a +/- shade.

#include "PronunciationScorer.h"

#include "Core/Phonetics/IpaText.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace LanguageTrainer
{
	namespace core
	{
		namespace scoring
		{
			namespace
			{
				// Python's round(x, digits): the decimal closest to the exact binary value, ties
				// to even (printf rounds the exact value in the default mode the same way), read
				// back as the closest double. Parsed by hand: no locale decimal separator.
				double PyRound(double value, int digits)
				{
					char text[512];
					std::snprintf(text, sizeof(text), "%.*f", digits, value);
					bool negative = false;
					double integer = 0.0;   // all digits as an exact integer (< 2^53 for our ranges)
					for (const char* c = text; *c != 0; ++c)
					{
						if (*c == '-')
							negative = true;
						else if (*c >= '0' && *c <= '9')
							integer = integer * 10.0 + double(*c - '0');
					}
					double scale = 1.0;
					for (int i = 0; i < digits; ++i)
						scale *= 10.0;
					const double result = integer / scale;   // one correctly rounded division
					return negative ? -result : result;
				}

				std::string FormatNoDecimals(double value)   // Python f"{value:.0f}"
				{
					char text[512];
					std::snprintf(text, sizeof(text), "%.0f", value);
					return text;
				}

				typedef std::pair<std::string, std::string> TPair;   // (reference, spoken), "" = gap

				struct SAlignment
				{
					std::vector<TPair> pairs;
					double perPhoneDistance = 0.0;
					double badBaseline = 0.0;
					double phonemeScore = 0.0;
					double recall = 0.0;
					double good = 0.0;
					double score = 0.0;
				};

				class CScorer : public IPronunciationScorer
				{
				public:
					CScorer(const SScoringCalibration& calibration, phonetics::IPhoneInventoryPtr inventory)
						: m_calibration(calibration)
						, m_inventory(std::move(inventory))
					{
						if (!m_inventory)
							throw CommonLib::CExcBase("Scorer: no phone inventory");
					}

					const SScoringCalibration& GetCalibration() const override
					{
						return m_calibration;
					}

					SPronunciationResult Score(const phonetics::TWordPhonemes& groups, const asr::TRecognizedPhones& recognized,
						const SScoreOptions& options) const override;

				private:
					class CCosts;

					typedef std::vector<std::pair<uint32_t, uint32_t>> TFrames;
					std::vector<std::string> Spoken(const asr::TRecognizedPhones& recognized, TFrames* frames = nullptr) const;
					SAlignment AlignAndScore(CCosts& costs, const std::vector<std::string>& reference,
						const std::vector<std::string>& spoken, const double* good) const;

					std::pair<std::vector<TPair>, double> EditAlignment(CCosts& costs, const std::vector<std::string>& reference,
						const std::vector<std::string>& spoken) const;
					double CappedPerPhoneDistance(const std::vector<TPair>& pairs, double distance, size_t referenceCount) const;
					double BadBaseline(CCosts& costs, const std::vector<std::string>& reference, const std::vector<std::string>& spoken) const;
					double ScoreFromDistance(double perPhoneDistance, double bad, double good) const;
					double Recall(CCosts& costs, const std::vector<TPair>& pairs) const;
					double OverproductionPenalty(size_t referenceCount, size_t spokenCount) const;
					EWordLevel WordLevel(double wordDistance, double good, double bad) const;
					std::vector<SWeakPhone> WeakPhones(CCosts& costs, const std::vector<TPair>& pairs, size_t maxCount) const;

				private:
					SScoringCalibration m_calibration;
					phonetics::IPhoneInventoryPtr m_inventory;
				};

				// Substitution costs of one Score() call, memoized (the bad baseline needs one
				// per reference x spoken pair).
				class CScorer::CCosts
				{
				public:
					explicit CCosts(const phonetics::IPhoneInventory& inventory)
						: m_inventory(inventory)
					{
					}

					double operator()(const std::string& a, const std::string& b)
					{
						if (a == b)
							return 0.0;
						std::string key;
						key.reserve(a.size() + b.size() + 1);
						key += a;
						key += '\x1F';
						key += b;
						const auto found = m_cache.find(key);
						if (found != m_cache.end())
							return found->second;
						const double cost = m_inventory.Distance(a, b);
						m_cache.emplace(std::move(key), cost);
						return cost;
					}

				private:
					const phonetics::IPhoneInventory& m_inventory;
					std::unordered_map<std::string, double> m_cache;
				};

				// The recognizer phones the scorer uses: the confidence gate (only when
				// insertionConfidenceMin > 0), then the same tokenizing and folding as the reference.
				// 'frames', when asked for, gets the recognizer frames of each returned phone; it is
				// left empty when they cannot be told (the folding joined sounds of two tokens).
				std::vector<std::string> CScorer::Spoken(const asr::TRecognizedPhones& recognized, TFrames* frames) const
				{
					std::vector<std::string> tokens;
					std::vector<const asr::SRecognizedPhone*> kept;
					tokens.reserve(recognized.size());
					for (const asr::SRecognizedPhone& phone : recognized)
					{
						if (m_calibration.insertionConfidenceMin > 0 && !(double(phone.confidence) >= m_calibration.insertionConfidenceMin))
							continue;
						tokens.push_back(phone.ipa);
						kept.push_back(&phone);
					}
					std::vector<std::string> spoken = phonetics::NormalizeRecognized(tokens);
					if (frames != nullptr)
					{
						// token by token the folding gives the same phones as all at once, unless it
						// joined across tokens: then the frames are not known
						frames->clear();
						std::vector<std::string> separately;
						for (size_t i = 0; i < tokens.size(); ++i)
						{
							// (the token twice: a single one would be read as running text, not as a token)
							const std::vector<std::string> twice = phonetics::NormalizeRecognized({ tokens[i], tokens[i] });
							for (size_t k = 0; k < twice.size() / 2; ++k)
							{
								separately.push_back(twice[k]);
								frames->emplace_back(kept[i]->firstFrame, kept[i]->lastFrame);
							}
						}
						if (separately != spoken)
							frames->clear();
					}
					return spoken;
				}

				std::pair<std::vector<TPair>, double> CScorer::EditAlignment(CCosts& costs, const std::vector<std::string>& reference,
					const std::vector<std::string>& spoken) const
				{
					enum EOp : uint8_t { None, Sub, Del, Ins };
					const size_t n = reference.size(), m = spoken.size();
					const size_t width = m + 1;
					std::vector<double> cost((n + 1) * width, 0.0);
					std::vector<uint8_t> back((n + 1) * width, None);
					for (size_t i = 1; i <= n; ++i)
					{
						cost[i * width] = double(i);
						back[i * width] = Del;
					}
					for (size_t j = 1; j <= m; ++j)
					{
						cost[j] = double(j);
						back[j] = Ins;
					}
					for (size_t i = 1; i <= n; ++i)
					{
						for (size_t j = 1; j <= m; ++j)
						{
							const double substitute = cost[(i - 1) * width + (j - 1)] + costs(reference[i - 1], spoken[j - 1]);
							const double remove = cost[(i - 1) * width + j] + 1.0;
							const double insert = cost[i * width + (j - 1)] + 1.0;
							const double best = (std::min)((std::min)(substitute, remove), insert);
							cost[i * width + j] = best;
							back[i * width + j] = best == substitute ? Sub : (best == remove ? Del : Ins);
						}
					}

					std::vector<TPair> pairs;
					pairs.reserve(n + m);
					size_t i = n, j = m;
					while (i > 0 || j > 0)
					{
						const uint8_t op = back[i * width + j];
						if (op == Sub)
						{
							pairs.emplace_back(reference[i - 1], spoken[j - 1]);
							--i;
							--j;
						}
						else if (op == Del)
						{
							pairs.emplace_back(reference[i - 1], std::string());
							--i;
						}
						else
						{
							pairs.emplace_back(std::string(), spoken[j - 1]);
							--j;
						}
					}
					std::reverse(pairs.begin(), pairs.end());
					return std::make_pair(std::move(pairs), cost[n * width + m]);
				}

				// Insertions grow with the spoken length, so a hallucinating recognizer could
				// floor a correct read: their part is capped per reference phone.
				double CScorer::CappedPerPhoneDistance(const std::vector<TPair>& pairs, double distance, size_t referenceCount) const
				{
					if (m_calibration.insertionCapPerPhone <= 0 || referenceCount == 0)
						return referenceCount != 0 ? distance / double(referenceCount) : 0.0;
					size_t insertions = 0;
					for (const TPair& pair : pairs)
						insertions += pair.first.empty() ? 1 : 0;
					const double insertionCost = double(insertions);
					const double cap = m_calibration.insertionCapPerPhone * double(referenceCount);
					const double capped = (distance - insertionCost) + (std::min)(insertionCost, cap);
					return capped / double(referenceCount);
				}

				// "Completely wrong" anchor of this attempt: the mean cost over all reference x
				// spoken pairs, widened toward badCeiling for short phrases (only ever up).
				double CScorer::BadBaseline(CCosts& costs, const std::vector<std::string>& reference, const std::vector<std::string>& spoken) const
				{
					if (reference.empty() || spoken.empty())
						return m_calibration.badBaselineDefault;
					// Python's sum() of floats (3.12+): Neumaier-compensated.
					double total = 0.0, compensation = 0.0;
					for (const std::string& r : reference)
					{
						for (const std::string& s : spoken)
						{
							const double x = costs(r, s);
							const double t = total + x;
							if (std::fabs(total) >= std::fabs(x))
								compensation += (total - t) + x;
							else
								compensation += (x - t) + total;
							total = t;
						}
					}
					if (compensation != 0.0 && std::isfinite(compensation))
						total += compensation;
					const double observed = total / double(reference.size() * spoken.size());
					if (m_calibration.badShrinkPhones <= 0)
						return observed;
					const double n = double(reference.size());
					const double trust = n / (n + m_calibration.badShrinkPhones);
					return trust * observed + (1.0 - trust) * (std::max)(observed, m_calibration.badCeiling);
				}

				double CScorer::ScoreFromDistance(double perPhoneDistance, double bad, double good) const
				{
					const double span = (std::max)(bad - good, m_calibration.badMinSpan);
					const double accuracy = 1.0 - (perPhoneDistance - good) / span;
					return PyRound((std::max)(0.0, (std::min)(1.0, accuracy)) * 100.0, 1);
				}

				double CScorer::Recall(CCosts& costs, const std::vector<TPair>& pairs) const
				{
					size_t recalled = 0, total = 0;
					for (const TPair& pair : pairs)
					{
						if (pair.first.empty())
							continue;
						++total;
						if (!pair.second.empty() && costs(pair.first, pair.second) < m_calibration.recallMaxDistance)
							++recalled;
					}
					return total != 0 ? double(recalled) / double(total) : 0.0;
				}

				// 0 while the spoken length stays within the tolerance band above the reference
				// length, rising to 1 as a long, different utterance runs past it.
				double CScorer::OverproductionPenalty(size_t referenceCount, size_t spokenCount) const
				{
					if (m_calibration.overproductionStrength <= 0 || referenceCount == 0)
						return 0.0;
					const double excess = (double(spokenCount) - double(referenceCount) * (1.0 + m_calibration.overproductionTolerance))
						/ double(referenceCount);
					if (excess <= 0.0)
						return 0.0;
					return (std::min)(1.0, m_calibration.overproductionStrength * excess);
				}

				EWordLevel CScorer::WordLevel(double wordDistance, double good, double bad) const
				{
					const double span = (std::max)(bad - good, m_calibration.badMinSpan);
					const double fraction = (wordDistance - good) / span;
					if (fraction <= m_calibration.wordGoodFraction)
						return EWordLevel::Good;
					if (fraction >= m_calibration.wordBadFraction)
						return EWordLevel::Bad;
					return EWordLevel::Ok;
				}

				// The reference phones pronounced worst: severity = cost to what was heard (1 when
				// dropped), skipped below recallMaxDistance, summed per phone, worst first.
				std::vector<SWeakPhone> CScorer::WeakPhones(CCosts& costs, const std::vector<TPair>& pairs, size_t maxCount) const
				{
					std::vector<SWeakPhone> totals;   // in order of first appearance, like a Python dict
					for (const TPair& pair : pairs)
					{
						if (pair.first.empty())
							continue;
						const double severity = pair.second.empty() ? 1.0 : costs(pair.first, pair.second);
						if (severity < m_calibration.recallMaxDistance)
							continue;
						auto entry = std::find_if(totals.begin(), totals.end(), [&](const SWeakPhone& weak) { return weak.phone == pair.first; });
						if (entry == totals.end())
						{
							totals.emplace_back();
							totals.back().phone = pair.first;
							entry = totals.end() - 1;
						}
						entry->severity += severity;
						entry->occurrences += 1;
					}
					std::stable_sort(totals.begin(), totals.end(), [](const SWeakPhone& a, const SWeakPhone& b) { return a.severity > b.severity; });
					if (totals.size() > maxCount)
						totals.resize(maxCount);
					for (SWeakPhone& weak : totals)
					{
						weak.severity = PyRound(weak.severity, 4);
						weak.exampleWord = m_inventory->ExampleWord(weak.phone, m_calibration.language);
					}
					return totals;
				}

				// 'good' null: the calibrated phonemeGood.
				SAlignment CScorer::AlignAndScore(CCosts& costs, const std::vector<std::string>& reference,
					const std::vector<std::string>& spoken, const double* good) const
				{
					if (reference.empty())
						throw CommonLib::CExcBase("Scorer: empty reference phoneme sequence");
					SAlignment result;
					double distance = 0.0;
					std::tie(result.pairs, distance) = EditAlignment(costs, reference, spoken);
					result.perPhoneDistance = CappedPerPhoneDistance(result.pairs, distance, reference.size());
					result.badBaseline = BadBaseline(costs, reference, spoken);
					result.good = good != nullptr ? *good : m_calibration.phonemeGood;
					result.phonemeScore = ScoreFromDistance(result.perPhoneDistance, result.badBaseline, result.good);
					result.recall = Recall(costs, result.pairs);
					const double baseScore = m_calibration.weightPhoneme * result.phonemeScore + m_calibration.weightWord * result.recall * 100.0;
					const double penalty = OverproductionPenalty(reference.size(), spoken.size());
					result.score = PyRound(baseScore * (1.0 - penalty), 1);
					return result;
				}

				SPronunciationResult CScorer::Score(const phonetics::TWordPhonemes& groups, const asr::TRecognizedPhones& recognized,
					const SScoreOptions& options) const
				{
					CCosts costs(*m_inventory);

					std::vector<std::string> reference;
					for (const phonetics::SWordPhonemes& group : groups)
						reference.insert(reference.end(), group.phones.begin(), group.phones.end());
					if (reference.empty())
						throw CommonLib::CExcBase("Scorer: the phrase has no phonemes");
					TFrames frames;   // of each spoken phone; empty: unknown
					const std::vector<std::string> spoken = Spoken(recognized, &frames);

					// Ceiling mode: the TTS take's own per-phone distance is the "flawless" anchor.
					double ceilingGood = 0.0;
					bool ceiling = false;
					if (!options.ceilingPhones.empty())
					{
						const std::vector<std::string> ceilingSpoken = Spoken(options.ceilingPhones);
						if (!ceilingSpoken.empty())
						{
							ceilingGood = AlignAndScore(costs, reference, ceilingSpoken, nullptr).perPhoneDistance;
							ceiling = true;
						}
					}
					const SAlignment aligned = AlignAndScore(costs, reference, spoken, ceiling ? &ceilingGood : nullptr);

					SPronunciationResult result;
					result.score = aligned.score;
					result.phonemeScore = aligned.phonemeScore;
					result.recall = aligned.recall;
					result.perPhoneDistance = aligned.perPhoneDistance;
					result.badBaseline = aligned.badBaseline;
					result.goodAnchor = aligned.good;
					result.ceilingAnchor = ceiling;
					result.overproduction = OverproductionPenalty(reference.size(), spoken.size());
					result.expectedPhones = reference;
					result.heardPhones = spoken;

					// Phone errors -> words: mean distance per word on the score's [good, bad]
					// window, nudged toward bad by the over-production penalty.
					std::vector<int32_t> wordOf;
					wordOf.reserve(reference.size());
					result.words.resize(groups.size());
					std::vector<double> distanceSum(groups.size(), 0.0);
					for (size_t wi = 0; wi < groups.size(); ++wi)
					{
						result.words[wi].word = groups[wi].word;
						result.words[wi].expected = groups[wi].phones;
						wordOf.insert(wordOf.end(), groups[wi].phones.size(), int32_t(wi));
					}
					size_t referenceIndex = 0;
					size_t spokenIndex = 0;
					for (const TPair& pair : aligned.pairs)
					{
						SPhoneAlignment step;
						step.reference = pair.first;
						step.spoken = pair.second;
						step.cost = pair.first.empty() || pair.second.empty() ? 1.0 : costs(pair.first, pair.second);
						if (!pair.first.empty())
						{
							if (referenceIndex < wordOf.size())
							{
								const int32_t wi = wordOf[referenceIndex];
								step.wordIndex = wi;
								SWordScore& word = result.words[size_t(wi)];
								if (!pair.second.empty())
								{
									if (spokenIndex < frames.size())
									{
										// where the word is in the take
										const int32_t first = int32_t(frames[spokenIndex].first);
										const int32_t last = int32_t(frames[spokenIndex].second);
										word.firstFrame = word.firstFrame < 0 ? first : (std::min)(word.firstFrame, first);
										word.lastFrame = (std::max)(word.lastFrame, last);
									}
									word.heard.push_back(pair.second);
									if (step.cost < m_calibration.recallMaxDistance)
										++word.recalled;
								}
								distanceSum[size_t(wi)] += step.cost;
							}
							++referenceIndex;
						}
						result.alignment.push_back(std::move(step));
						if (!pair.second.empty())
							++spokenIndex;

						if (!pair.second.empty())
						{
							SRecognizedUnit unit;
							unit.phone = pair.second;
							unit.correct = !pair.first.empty() && costs(pair.first, pair.second) < m_calibration.recallMaxDistance;
							result.recognizedUnits.push_back(std::move(unit));
						}
					}
					for (size_t wi = 0; wi < groups.size(); ++wi)
					{
						SWordScore& word = result.words[wi];
						word.distance = groups[wi].phones.empty() ? 0.0 : distanceSum[wi] / double(groups[wi].phones.size());
						const double penalised = word.distance + result.overproduction * (std::max)(0.0, aligned.badBaseline - word.distance);
						word.level = WordLevel(penalised, aligned.good, aligned.badBaseline);
						if (word.level == EWordLevel::Bad)
							result.wordsWithErrors.push_back(word.word);
					}
					result.weakPhones = WeakPhones(costs, aligned.pairs, 3);

					// 0..5 bucket, its percent band and the +/- shade.
					const std::vector<double>& cutpoints = m_calibration.bucketCutpoints;
					if (cutpoints.empty())
					{
						result.bucket = -1;
						result.passed = result.score >= m_calibration.scoreThreshold;
						result.displayPercent = result.score;
						result.gradeValue = -1.0;
					}
					else
					{
						int32_t bucket = 0;
						for (double cut : cutpoints)
							bucket += result.score >= cut ? 1 : 0;
						result.bucket = bucket;
						result.passed = bucket >= m_calibration.passBucket;

						const auto band = m_calibration.bucketPercent.find(bucket);
						result.displayPercent = band != m_calibration.bucketPercent.end()
							? PyRound((band->second.first + band->second.second) / 2.0, 1) : result.score;

						const double lo = bucket == 0 ? 0.0 : cutpoints[size_t(bucket) - 1];
						const double hi = size_t(bucket) == cutpoints.size() ? 100.0 : cutpoints[size_t(bucket)];
						const double fraction = hi > lo ? (result.score - lo) / (hi - lo) : 0.5;
						const int third = (std::min)(2, (std::max)(0, int(fraction * 3)));
						static const char* const Shades[3] = { "-", "", "+" };
						result.gradeLabel = std::to_string(bucket) + Shades[third];
						result.gradeValue = PyRound(double(bucket) + double(third - 1) / 3.0, 2);
					}

					result.feedback = "Score: " + FormatNoDecimals(result.score) + "/100 " + (result.passed ? "(passed)" : "(try again)");
					if (!result.wordsWithErrors.empty())
					{
						result.feedback += "\n\xE2\x9D\x8C You need to better pronounce these words: ";
						for (size_t i = 0; i < result.wordsWithErrors.size(); ++i)
							result.feedback += (i == 0 ? "" : ", ") + result.wordsWithErrors[i];
					}
					else if (result.passed)
						result.feedback += "\n\xE2\x9C\x85 Great pronunciation!";
					return result;
				}

				class CScorerFactory : public IPronunciationScorerFactory
				{
				public:
					SScoringCalibration LoadCalibration(const std::string& path) override
					{
						std::ifstream stream(std::filesystem::u8path(path), std::ios::binary);
						if (!stream)
							throw CommonLib::CExcBase("Scorer: cannot open the calibration '{0}'", path);
						std::stringstream text;
						text << stream.rdbuf();
						return ParseCalibration(text.str(), path);
					}

					IPronunciationScorerPtr CreateScorer(const SScoringCalibration& calibration, phonetics::IPhoneInventoryPtr inventory) override
					{
						return std::make_shared<CScorer>(calibration, std::move(inventory));
					}
				};

				double Number(const nlohmann::json& object, const char* key, double fallback, const std::string& origin)
				{
					const auto found = object.find(key);
					if (found == object.end())
						return fallback;
					if (!found->is_number())
						throw CommonLib::CExcBase("Scorer: '{0}': \"{1}\" is not a number", origin, std::string(key));
					return found->get<double>();
				}
			}

			const char* WordLevelName(EWordLevel level)
			{
				switch (level)
				{
				case EWordLevel::Good: return "good";
				case EWordLevel::Ok: return "ok";
				case EWordLevel::Bad: return "bad";
				}
				return "good";
			}

			SScoringCalibration ParseCalibration(const std::string& json, const std::string& origin)
			{
				nlohmann::json root;
				try
				{
					root = nlohmann::json::parse(json);
				}
				catch (const std::exception& exc)
				{
					throw CommonLib::CExcBase("Scorer: '{0}' is not valid JSON: {1}", origin, std::string(exc.what()));
				}
				if (!root.is_object())
					throw CommonLib::CExcBase("Scorer: '{0}' is not a JSON object", origin);

				SScoringCalibration c;
				if (root.contains("language") && root["language"].is_string())
					c.language = root["language"].get<std::string>();
				c.phonemeGood = Number(root, "phoneme_good", c.phonemeGood, origin);
				c.badShrinkPhones = Number(root, "bad_shrink_phones", c.badShrinkPhones, origin);
				c.badCeiling = Number(root, "bad_ceiling", c.badCeiling, origin);
				c.insertionCapPerPhone = Number(root, "insertion_cap_per_phone", c.insertionCapPerPhone, origin);
				c.insertionConfidenceMin = Number(root, "insertion_conf_min", c.insertionConfidenceMin, origin);
				if (root.contains("insertion_conf_agg") && root["insertion_conf_agg"].is_string())
					c.insertionConfidenceAggregation = root["insertion_conf_agg"].get<std::string>();
				c.recallMaxDistance = Number(root, "recall_max_dist", c.recallMaxDistance, origin);
				c.weightPhoneme = Number(root, "weight_phoneme", c.weightPhoneme, origin);
				c.weightWord = Number(root, "weight_word", c.weightWord, origin);
				c.wordGoodFraction = Number(root, "word_good_frac", c.wordGoodFraction, origin);
				c.wordBadFraction = Number(root, "word_bad_frac", c.wordBadFraction, origin);
				c.overproductionTolerance = Number(root, "overproduction_tolerance", c.overproductionTolerance, origin);
				c.overproductionStrength = Number(root, "overproduction_strength", c.overproductionStrength, origin);
				c.passBucket = int32_t(Number(root, "pass_bucket", c.passBucket, origin));
				c.scoreThreshold = Number(root, "score_threshold", c.scoreThreshold, origin);

				const auto buckets = root.find("buckets");
				if (buckets != root.end() && buckets->is_object())
				{
					const auto cutpoints = buckets->find("cutpoints");
					if (cutpoints != buckets->end())
					{
						if (!cutpoints->is_array())
							throw CommonLib::CExcBase("Scorer: '{0}': \"cutpoints\" is not an array", origin);
						for (const nlohmann::json& cut : *cutpoints)
						{
							if (!cut.is_number())
								throw CommonLib::CExcBase("Scorer: '{0}': a cutpoint is not a number", origin);
							c.bucketCutpoints.push_back(cut.get<double>());
						}
					}
				}
				const auto percent = root.find("bucket_to_percent");
				if (percent != root.end() && percent->is_object())
				{
					for (auto item = percent->begin(); item != percent->end(); ++item)
					{
						if (!item->is_array() || item->size() != 2 || !(*item)[0].is_number() || !(*item)[1].is_number())
							continue;   // the reference falls back to the raw score for such a band
						char* end = nullptr;
						const long bucket = std::strtol(item.key().c_str(), &end, 10);
						if (end == item.key().c_str() || *end != 0)
							continue;
						c.bucketPercent[int32_t(bucket)] = std::make_pair((*item)[0].get<double>(), (*item)[1].get<double>());
					}
				}
				return c;
			}

			SScoringCalibration EnglishCalibration()
			{
				// calibration_en.json, fitted on 400 human-graded English takes.
				SScoringCalibration c;
				c.language = "en";
				c.phonemeGood = 0.065705;
				c.bucketCutpoints = { 9.97, 12.12, 55.5, 79.5, 98.5 };
				c.bucketPercent = { { 0, { 0.0, 30.0 } }, { 1, { 30.0, 55.0 } }, { 2, { 55.0, 75.0 } },
					{ 3, { 75.0, 90.0 } }, { 4, { 90.0, 95.0 } }, { 5, { 95.0, 100.0 } } };
				return c;
			}

			void LocateWords(SPronunciationResult& result, double frameSeconds)
			{
				const double before = 0.25;   // seconds at most before the first sound,
				const double after = 0.35;    // and after the last one
				std::vector<SWordScore*> located;
				for (SWordScore& word : result.words)
				{
					word.startSeconds = word.endSeconds = -1.0;
					if (word.firstFrame >= 0 && word.lastFrame >= word.firstFrame)
						located.push_back(&word);
				}
				for (size_t i = 0; i < located.size(); ++i)
				{
					const double first = double(located[i]->firstFrame) * frameSeconds;
					const double last = double(located[i]->lastFrame + 1) * frameSeconds;
					double start = first - before;
					double end = last + after;
					if (i > 0)
						start = (std::max)(start, (double(located[i - 1]->lastFrame + 1) * frameSeconds + first) / 2.0);
					if (i + 1 < located.size())
						end = (std::min)(end, (last + double(located[i + 1]->firstFrame) * frameSeconds) / 2.0);
					located[i]->startSeconds = (std::max)(0.0, (std::min)(start, first));
					located[i]->endSeconds = (std::max)(end, last);
					if (result.audioSeconds > 0.0)
						located[i]->endSeconds = (std::min)(result.audioSeconds, located[i]->endSeconds);
				}
			}

			IPronunciationScorerFactoryPtr CreatePronunciationScorerFactory()
			{
				return std::make_shared<CScorerFactory>();
			}
		}
	}
}
