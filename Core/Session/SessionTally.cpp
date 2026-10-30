#include "SessionTally.h"

#include "Core/Common/Text.h"

#include <cmath>
#include <cstdio>

namespace LanguageTrainer
{
	namespace core
	{
		namespace session
		{
			const char* ToString(EQuality quality)
			{
				switch (quality)
				{
				case EQuality::Excellent: return "Excellent";
				case EQuality::Good: return "Good";
				case EQuality::NeedsWork: return "Needs work";
				case EQuality::Poor: return "Poor";
				case EQuality::Weak: return "Weak";
				case EQuality::Unscored: return "Scoring off";
				}
				return "";
			}

			EVerdictTone ToneOf(EQuality quality)
			{
				switch (quality)
				{
				case EQuality::Excellent:
				case EQuality::Good:
					return EVerdictTone::Good;
				case EQuality::NeedsWork:
					return EVerdictTone::Warning;
				case EQuality::Poor:
				case EQuality::Weak:
					return EVerdictTone::Bad;
				case EQuality::Unscored:
					break;
				}
				return EVerdictTone::Neutral;
			}

			namespace
			{
				EQuality BucketQuality(int32_t bucket)
				{
					if (bucket >= 5)
						return EQuality::Excellent;
					if (bucket >= 4)
						return EQuality::Good;
					if (bucket >= 3)
						return EQuality::NeedsWork;
					if (bucket >= 2)
						return EQuality::Poor;
					return EQuality::Weak;
				}

				EQuality ScoreQuality(double score)
				{
					if (score < 40)
						return EQuality::Weak;
					if (score < 55)
						return EQuality::Poor;
					if (score < 70)
						return EQuality::NeedsWork;
					if (score < 85)
						return EQuality::Good;
					return EQuality::Excellent;
				}

				// Python f"{value:.0f}" (round half to even, like printf)
				std::string Whole(double value)
				{
					char text[32] = {};
					std::snprintf(text, sizeof(text), "%.0f", value);
					return text;
				}
			}

			STakeMark MarkOf(const scoring::SPronunciationResult& result)
			{
				STakeMark mark;
				if (!result.scored)
					return mark;
				mark.scored = true;
				if (result.bucket >= 0 && !result.gradeLabel.empty())
				{
					mark.graded = true;
					mark.value = result.gradeValue;
					mark.text = result.gradeLabel;
					mark.quality = BucketQuality(result.bucket);
				}
				else if (result.bucket >= 0)
				{
					// bucketized but ungraded (defensive, as in the reference): the band midpoint
					mark.value = result.displayPercent;
					mark.text = Whole(result.displayPercent);
					mark.quality = BucketQuality(result.bucket);
				}
				else
				{
					mark.value = result.score;
					mark.text = Whole(result.score);
					mark.quality = ScoreQuality(result.score);
				}
				return mark;
			}

			CSessionTally::CSessionTally(size_t historyLimit)
				: m_historyLimit(historyLimit == 0 ? 1 : historyLimit)
			{
			}

			void CSessionTally::SetHistoryLimit(size_t limit)
			{
				m_historyLimit = limit == 0 ? 1 : limit;
				while (m_history.size() > m_historyLimit)
					m_history.pop_front();
				++m_revision;
			}

			void CSessionTally::AddAttempt(const SAttemptPtr& attempt)
			{
				if (!attempt)
					return;
				SHistoryEntry entry;
				entry.phrase = attempt->phrase;
				entry.attempt = attempt;
				if (!attempt->mark.scored)
				{
					entry.kind = SHistoryEntry::EKind::Unscored;
					Append(entry);
					return;
				}

				entry.kind = SHistoryEntry::EKind::Attempt;
				entry.trend = Trend(attempt->phrase, attempt->mark);

				const std::string phrase = common::StripText(attempt->phrase);
				if (!phrase.empty())
				{
					// A different phrase starts a fresh column of attempts; returning to an
					// earlier phrase restarts it too (its best is kept).
					if (!m_hasCurrent || phrase != m_currentPhrase)
					{
						m_hasCurrent = true;
						m_currentPhrase = phrase;
						m_stats.currentAttempts.clear();
					}
					const double value = attempt->mark.value;
					m_stats.currentAttempts.push_back(value);
					auto best = m_phraseBest.find(phrase);
					if (best == m_phraseBest.end())
						m_phraseBest.emplace(phrase, value);
					else if (value > best->second)
						best->second = value;

					// The reference sums with Python's sum(); the means agree to the last bits
					// for the handful of phrases of a session.
					double total = 0.0;
					for (const auto& item : m_phraseBest)
						total += item.second;
					m_stats.phrases = uint32_t(m_phraseBest.size());
					m_stats.average = total / double(m_phraseBest.size());
					m_stats.maximum = attempt->mark.graded ? 5.0 : 100.0;
					m_stats.takes += 1;
					if (attempt->result.passed)
						m_stats.passed += 1;
				}
				Append(entry);
			}

			void CSessionTally::AddError(const std::string& phrase, const std::string& message)
			{
				SHistoryEntry entry;
				entry.kind = SHistoryEntry::EKind::Error;
				entry.phrase = phrase;
				entry.text = message;
				Append(entry);
			}

			std::vector<SHistoryEntry> CSessionTally::GetHistory() const
			{
				return std::vector<SHistoryEntry>(m_history.begin(), m_history.end());
			}

			void CSessionTally::Append(SHistoryEntry entry)
			{
				m_history.push_back(std::move(entry));
				while (m_history.size() > m_historyLimit)
					m_history.pop_front();
				++m_revision;
			}

			// This take vs the most recent earlier attempt of the same phrase still in the
			// history, compared on the displayed mark: equal grade texts read "same", otherwise
			// the value behind them decides ("4-" < "4" does not order as text); without texts,
			// the rounded scores (82.4 vs 81.6 is "same").
			ETrend CSessionTally::Trend(const std::string& phrase, const STakeMark& mark) const
			{
				for (auto it = m_history.rbegin(); it != m_history.rend(); ++it)
				{
					if (it->kind != SHistoryEntry::EKind::Attempt || it->phrase != phrase || !it->attempt)
						continue;
					const STakeMark& previous = it->attempt->mark;
					if (!mark.text.empty() && !previous.text.empty())
					{
						if (mark.text == previous.text)
							return ETrend::Same;
						return mark.value > previous.value ? ETrend::Up : ETrend::Down;
					}
					const double now = std::nearbyint(mark.value);       // Python round(): half to even
					const double before = std::nearbyint(previous.value);
					if (now > before)
						return ETrend::Up;
					if (now < before)
						return ETrend::Down;
					return ETrend::Same;
				}
				return ETrend::None;
			}
		}
	}
}
