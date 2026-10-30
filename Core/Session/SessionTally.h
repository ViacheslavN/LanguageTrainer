#pragma once

#include "Core/Audio/Player.h"
#include "Core/Audio/Recorder.h"
#include "Core/Prosody/ProsodyAnalyzer.h"
#include "Core/Scoring/ScoringTypes.h"

#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace session
		{
			// The verdict a take reads as (reference ui.py _bucket_quality / _quality_label). Keyed to
			// the engine's pass bucket, so the label never contradicts SPronunciationResult::passed.
			enum class EQuality
			{
				Excellent,  // bucket 5, or score >= 85
				Good,       // bucket 4 (passed), or score >= 70
				NeedsWork,  // bucket 3, or score >= 55: the near miss
				Poor,       // bucket 2, or score >= 40
				Weak,       // below
				Unscored    // the none engine
			};

			const char* ToString(EQuality quality);   // "Excellent", "Good", "Needs work", ...

			// The colour family a UI paints a verdict in (reference THEME good / warn / bad).
			enum class EVerdictTone
			{
				Good,
				Warning,
				Bad,
				Neutral
			};

			EVerdictTone ToneOf(EQuality quality);

			// How a scored take is shown and tallied (reference ui.py show_feedback): the grade
			// ("4+", value 4.33 on the 0..5 axis) when the engine grades, else the 0..100 score.
			struct STakeMark
			{
				bool scored = false;
				bool graded = false;    // value is on the 0..5 grade axis, else 0..100
				double value = 0.0;     // what the tally averages and the trend compares
				std::string text;       // "4+", or "87"
				EQuality quality = EQuality::Unscored;
			};

			STakeMark MarkOf(const scoring::SPronunciationResult& result);

			enum class ETrend
			{
				None,       // no earlier attempt of this phrase in the history
				Up,
				Same,
				Down
			};

			// One finished take, kept for replay and the history panel.
			struct SAttempt
			{
				uint64_t id = 0;                         // increases with each take of the session
				std::string phrase;
				std::string voice;                       // the reference voice of the phrase
				scoring::SPronunciationResult result;
				STakeMark mark;
				audio::SUtterancePtr recording;          // what the user said (16 kHz)
				audio::SAudioClipPtr reference;          // the TTS take scored against (null without TTS)
				std::shared_ptr<const prosody::SProsodyComparison> prosody;   // null unless analysed
				std::chrono::system_clock::time_point time;
				uint32_t repeatIndex = 0;                // 0 = the first take of this phrase in a row
			};

			typedef std::shared_ptr<const SAttempt> SAttemptPtr;

			// One row of the attempt history (reference SessionState records).
			struct SHistoryEntry
			{
				enum class EKind
				{
					Attempt,    // a scored take
					Unscored,   // a take with the none engine
					Error       // a message ("Audio is too short ...")
				};

				EKind kind = EKind::Attempt;
				std::string phrase;
				std::string text;          // the error message (kind Error)
				SAttemptPtr attempt;       // kind Attempt / Unscored
				ETrend trend = ETrend::None;
			};

			// The progress ring (reference SessionState.record_take).
			struct SSessionStats
			{
				uint32_t phrases = 0;                 // distinct phrases scored this session
				double average = 0.0;                 // mean of each phrase's best mark
				double maximum = 100.0;               // the scale: 5 when graded, 100 otherwise
				std::vector<double> currentAttempts;  // marks of the current phrase's takes, oldest first
				uint32_t takes = 0;                   // scored takes in all
				uint32_t passed = 0;
			};

			// The per-session bookkeeping of the reference session.py, free of threads and UI:
			// the average of the best mark per phrase (repeating a hard phrase never drags it
			// down), the takes of the current phrase, and the bounded history with trends.
			class CSessionTally
			{
			public:
				explicit CSessionTally(size_t historyLimit = 10);

				// A scored take: updates the stats (blank phrases are ignored) and appends a
				// history row with its trend. Unscored takes only add a history row.
				void AddAttempt(const SAttemptPtr& attempt);
				void AddError(const std::string& phrase, const std::string& message);

				const SSessionStats& GetStats() const { return m_stats; }
				std::vector<SHistoryEntry> GetHistory() const;   // oldest first
				uint64_t GetRevision() const { return m_revision; }

				void SetHistoryLimit(size_t limit);

			private:
				ETrend Trend(const std::string& phrase, const STakeMark& mark) const;
				void Append(SHistoryEntry entry);

			private:
				size_t m_historyLimit;
				std::map<std::string, double> m_phraseBest;
				std::string m_currentPhrase;
				bool m_hasCurrent = false;
				SSessionStats m_stats;
				std::deque<SHistoryEntry> m_history;
				uint64_t m_revision = 0;
			};
		}
	}
}
