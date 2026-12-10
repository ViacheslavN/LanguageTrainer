// The phoneme engine (a port of the reference analyze()) and the none engine.
//
//   phrase --espeak-ng--> reference phones --+
//                                            +--> scorer --> score, grade, word levels
//   take --wav2vec2--> heard phones ---------+       ^
//   TTS take --wav2vec2--> its phones --(ceiling)----+  "flawless" anchor of this phrase

#include "PronunciationEngine.h"

#include "Core/Audio/ResamplerFactory.h"
#include "Core/Phonetics/FeatureTable.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <tuple>

namespace LanguageTrainer
{
	namespace core
	{
		namespace scoring
		{
			namespace
			{
				typedef std::chrono::steady_clock TClock;

				double SecondsSince(TClock::time_point started)
				{
					return std::chrono::duration<double>(TClock::now() - started).count();
				}

				// Content key of a TTS take for the ceiling cache (reference: SHA-1 of the samples,
				// shape and rate; a 64-bit FNV-1a plus the sizes is plenty for 8 entries).
				struct SClipKey
				{
					uint64_t hash = 0;
					size_t samples = 0;
					uint32_t rate = 0;
					uint16_t channels = 0;

					bool operator<(const SClipKey& other) const
					{
						return std::tie(hash, samples, rate, channels) < std::tie(other.hash, other.samples, other.rate, other.channels);
					}
				};

				SClipKey KeyOf(const audio::SAudioClip& clip)
				{
					SClipKey key;
					key.hash = 1469598103934665603ull;
					const unsigned char* bytes = reinterpret_cast<const unsigned char*>(clip.samples.data());
					const size_t count = clip.samples.size() * sizeof(float);
					for (size_t i = 0; i < count; ++i)
						key.hash = (key.hash ^ bytes[i]) * 1099511628211ull;
					key.samples = clip.samples.size();
					key.rate = clip.format.sampleRate;
					key.channels = clip.format.channels;
					return key;
				}

				void Progress(common::IProgressListener* progress, const char* stage, uint64_t done, uint64_t total)
				{
					if (progress != nullptr)
						progress->OnProgress(stage, done, total);
				}

				class CPhonemeEngine : public IPronunciationEngine
				{
				public:
					CPhonemeEngine(const SPronunciationEngineConfig& config, common::SLanguageProfilePtr language)
						: m_config(config)
						, m_language(std::move(language))
					{
						m_config.recognizer.minConfidence = 0.0f;   // the scorer applies the calibrated gate
					}

					EEngineType GetType() const override { return EEngineType::Phoneme; }
					common::SLanguageProfilePtr GetLanguage() const override { return m_language; }

					bool IsLoaded() const override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						return m_scorer != nullptr;
					}

					SScoringCalibration GetCalibration() const override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						return m_scorer ? m_scorer->GetCalibration() : SScoringCalibration();
					}

					void Load(common::IProgressListener* progress, const common::ICancelToken* cancel) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_scorer)
							return;
						const uint64_t steps = 4;

						Progress(progress, "Scoring calibration", 0, steps);
						const SScoringCalibration calibration = ResolveCalibration(*m_language, m_config.calibrationDir);
						phonetics::IPhoneInventoryPtr inventory = m_config.inventory ? m_config.inventory : phonetics::CreatePanphonInventory();
						IPronunciationScorerPtr scorer = CreatePronunciationScorerFactory()->CreateScorer(calibration, inventory);
						if (common::IsCancelled(cancel))
							return;

						Progress(progress, "espeak-ng", 1, steps);
						phonetics::IPhonemizerPtr phonemizer = m_config.phonemizerFactory->CreatePhonemizer(m_language->espeakVoice);
						if (common::IsCancelled(cancel))
							return;

						Progress(progress, "Speech recognizer", 2, steps);
						asr::IPhonemeRecognizerPtr recognizer = m_config.recognizerFactory->CreateRecognizer(m_config.recognizer);
						if (common::IsCancelled(cancel))
							return;

						// Warm-up: the first recognition, phonemization and feature lookup are slow.
						Progress(progress, "Warm-up", 3, steps);
						recognizer->WarmUp();
						phonemizer->Phonemize("warm up");
						phonetics::CFeatureTable::Get();
						if (common::IsCancelled(cancel))
							return;

						m_recognizer = recognizer;
						m_phonemizer = phonemizer;
						m_scorer = scorer;
						Progress(progress, "Ready", steps, steps);
					}

					SPronunciationResult Analyze(const SAnalysisRequest& request, const common::ICancelToken* cancel) override
					{
						const TClock::time_point started = TClock::now();
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!m_scorer)
							throw CommonLib::CExcBase("PhonemeEngine: Analyze() before Load()");
						if (!request.utterance)
							throw CommonLib::CExcBase("PhonemeEngine: no recording to analyze");

						SPronunciationResult cancelled;
						cancelled.scored = false;

						// Reference phones of the phrase, one group per whitespace token.
						const phonetics::TWordPhonemes words = m_phonemizer->Phonemize(request.referenceText);
						size_t phones = 0;
						for (const phonetics::SWordPhonemes& word : words)
							phones += word.phones.size();
						if (phones == 0)
							throw CommonLib::CExcBase("PhonemeEngine: espeak-ng produced no phonemes for '{0}'", request.referenceText);
						if (common::IsCancelled(cancel))
							return cancelled;

						// The take.
						const std::vector<float> take = PrepareWaveform(request.utterance->samples, request.utterance->format);
						const TClock::time_point recognizeStarted = TClock::now();
						asr::SRecognitionResult heard;
						if (!take.empty())
							heard = m_recognizer->Recognize(take.data(), take.size(), cancel);
						const double recognizeSeconds = SecondsSince(recognizeStarted);
						if (common::IsCancelled(cancel))
							return cancelled;

						// Ceiling anchor from the TTS take (recognized once per take, then cached).
						SScoreOptions options;
						if (m_config.goodMode == EGoodMode::Ceiling && request.referenceAudio && !request.referenceAudio->samples.empty())
						{
							options.ceilingPhones = RecognizeReference(*request.referenceAudio, cancel);
							if (common::IsCancelled(cancel))
								return cancelled;
						}

						SPronunciationResult result = m_scorer->Score(words, heard.phones, options);
						result.audioSeconds = double(take.size()) / double(asr::IPhonemeRecognizer::SampleRate);
						LocateWords(result, heard.frameSeconds);
						result.recognizeSeconds = recognizeSeconds;
						result.analyzeSeconds = SecondsSince(started);
						return result;
					}

				private:
					asr::TRecognizedPhones RecognizeReference(const audio::SAudioClip& clip, const common::ICancelToken* cancel)
					{
						const SClipKey key = KeyOf(clip);
						const auto found = m_ceilingCache.find(key);
						if (found != m_ceilingCache.end())
							return found->second;

						const std::vector<float> wav = PrepareWaveform(clip.samples, clip.format);
						const asr::SRecognitionResult recognized = m_recognizer->Recognize(wav.data(), wav.size(), cancel);
						if (common::IsCancelled(cancel))
							return asr::TRecognizedPhones();
						if (m_ceilingCache.size() >= (std::max)(m_config.ceilingCacheSize, 1u))
							m_ceilingCache.clear();   // tiny and self-clearing, as in the reference
						m_ceilingCache[key] = recognized.phones;
						return recognized.phones;
					}

				private:
					SPronunciationEngineConfig m_config;
					common::SLanguageProfilePtr m_language;

					mutable std::mutex m_mutex;   // Load / Analyze / the cache, one at a time
					asr::IPhonemeRecognizerPtr m_recognizer;
					phonetics::IPhonemizerPtr m_phonemizer;
					IPronunciationScorerPtr m_scorer;
					std::map<SClipKey, asr::TRecognizedPhones> m_ceilingCache;
				};

				// Scoring off: no model, every take accepted, the UI shows "scoring off".
				class CNoneEngine : public IPronunciationEngine
				{
				public:
					explicit CNoneEngine(common::SLanguageProfilePtr language)
						: m_language(std::move(language))
					{
					}

					EEngineType GetType() const override { return EEngineType::None; }
					common::SLanguageProfilePtr GetLanguage() const override { return m_language; }
					void Load(common::IProgressListener* progress, const common::ICancelToken*) override { Progress(progress, "Ready", 1, 1); }
					bool IsLoaded() const override { return true; }
					SScoringCalibration GetCalibration() const override { return SScoringCalibration(); }

					SPronunciationResult Analyze(const SAnalysisRequest& request, const common::ICancelToken*) override
					{
						SPronunciationResult result;
						result.scored = false;
						result.passed = true;
						result.feedback = "Pronunciation scoring is off - compare the takes by ear.";
						if (request.utterance)
							result.audioSeconds = request.utterance->DurationSeconds();
						return result;
					}

				private:
					common::SLanguageProfilePtr m_language;
				};

				class CEngineFactory : public IPronunciationEngineFactory
				{
				public:
					explicit CEngineFactory(const SPronunciationEngineConfig& config)
						: m_config(config)
					{
					}

					std::vector<EEngineType> GetEngines(const common::SLanguageProfile& language) const override
					{
						std::vector<EEngineType> engines;
						if (!language.espeakVoice.empty() && m_config.recognizerFactory && m_config.phonemizerFactory)
							engines.push_back(EEngineType::Phoneme);
						engines.push_back(EEngineType::None);
						return engines;
					}

					IPronunciationEnginePtr CreateEngine(EEngineType type, common::SLanguageProfilePtr language) override
					{
						if (!language)
							throw CommonLib::CExcBase("PronunciationEngine: no language");
						switch (type)
						{
						case EEngineType::Phoneme:
							if (!m_config.recognizerFactory || !m_config.phonemizerFactory)
								throw CommonLib::CExcBase("PronunciationEngine: the phoneme engine needs a recognizer and a phonemizer factory");
							if (language->espeakVoice.empty())
								throw CommonLib::CExcBase("PronunciationEngine: language '{0}' has no espeak-ng voice", language->id);
							return std::make_shared<CPhonemeEngine>(m_config, language);
						case EEngineType::None:
							return std::make_shared<CNoneEngine>(language);
						case EEngineType::Acoustic:
							break;
						}
						throw CommonLib::CExcBase("PronunciationEngine: the '{0}' engine is not available", std::string(ToString(type)));
					}

				private:
					SPronunciationEngineConfig m_config;
				};
			}

			// The reference prepare_waveform: mono (channel mean), then librosa.resample
			// (soxr HQ) to 16 kHz, cut or zero-padded to ceil(frames * 16000 / rate).
			std::vector<float> PrepareWaveform(const std::vector<float>& samples, const audio::SAudioFormat& format)
			{
				const uint32_t target = asr::IPhonemeRecognizer::SampleRate;
				const size_t channels = format.channels == 0 ? 1 : format.channels;
				const size_t frames = samples.size() / channels;
				std::vector<float> mono;
				if (channels == 1)
					mono.assign(samples.begin(), samples.begin() + std::ptrdiff_t(frames));
				else
				{
					mono.resize(frames);
					for (size_t f = 0; f < frames; ++f)
					{
						float sum = 0.0f;
						for (size_t c = 0; c < channels; ++c)
							sum += samples[f * channels + c];
						mono[f] = sum / float(channels);
					}
				}
				if (format.sampleRate == target || mono.empty())
					return mono;

				audio::IResamplerPtr resampler = audio::CreateResampler(format.sampleRate, target, 1, audio::EResamplerQuality::High);
				std::vector<float> out;
				out.reserve(size_t(double(frames) * target / format.sampleRate) + 64);
				resampler->Process(mono.data(), mono.size(), out);
				resampler->Flush(out);
				const size_t wanted = size_t(std::ceil(double(frames) * (double(target) / double(format.sampleRate))));
				out.resize(wanted, 0.0f);
				return out;
			}

			const char* ToString(EEngineType type)
			{
				switch (type)
				{
				case EEngineType::Phoneme: return "phoneme";
				case EEngineType::Acoustic: return "acoustic";
				case EEngineType::None: return "none";
				}
				return "unknown";
			}

			SScoringCalibration ResolveCalibration(const common::SLanguageProfile& language, const std::string& calibrationDir, bool* fallback)
			{
				if (fallback != nullptr)
					*fallback = false;
				if (!calibrationDir.empty() && !language.calibrationFile.empty())
				{
					const std::filesystem::path path = std::filesystem::u8path(calibrationDir) / std::filesystem::u8path(language.calibrationFile);
					std::error_code ec;
					if (std::filesystem::exists(path, ec))
					{
						SScoringCalibration calibration = CreatePronunciationScorerFactory()->LoadCalibration(path.u8string());
						if (calibration.language.empty())
							calibration.language = language.languageCode;
						return calibration;
					}
				}
				// The reference falls back to the English calibration for a language without one
				// (its numbers, under the language's own code: no English example words).
				if (fallback != nullptr)
					*fallback = language.languageCode != "en";
				SScoringCalibration calibration = EnglishCalibration();
				if (!language.languageCode.empty())
					calibration.language = language.languageCode;
				return calibration;
			}

			IPronunciationEngineFactoryPtr CreatePronunciationEngineFactory(const SPronunciationEngineConfig& config)
			{
				return std::make_shared<CEngineFactory>(config);
			}
		}
	}
}
