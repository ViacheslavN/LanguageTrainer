#pragma once

#include "Core/Audio/Player.h"

#include <memory>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace prosody
		{
			// Pitch and loudness over time of one utterance (reference prosody.py: pyin F0,
			// RMS energy), measured on the same 16 kHz, silence-trimmed signal as the score.
			struct SProsodyContour
			{
				double frameSeconds = 0.0;
				std::vector<float> f0Hz;       // interpolated over unvoiced gaps; 0 before the first voiced frame
				std::vector<float> energy;     // RMS, linear
				std::vector<bool> voiced;      // per frame: was F0 detected
			};

			// "You vs reference", what the UI overlays as sparklines. Engine-independent and
			// optional: computed only while the prosody panel is open, never part of the grade.
			struct SProsodyComparison
			{
				SProsodyContour user;
				SProsodyContour reference;
				float pitchCorrelation = 0.0f;   // -1..1, after time alignment, in semitones
				float energyCorrelation = 0.0f;  // -1..1
				float durationRatio = 0.0f;      // user / reference speaking time
			};

			// Blocking; call from a worker thread. Thread-safe.
			class IProsodyAnalyzer
			{
			public:
				virtual ~IProsodyAnalyzer() = default;

				// Any format; converted to 16 kHz mono and trimmed internally.
				virtual SProsodyContour Extract(const audio::SAudioClip& clip) const = 0;

				// Reference contours are cached per clip by the implementation (repeats of a phrase).
				virtual SProsodyComparison Compare(const audio::SAudioClip& user, const audio::SAudioClip& reference) const = 0;
			};

			typedef std::shared_ptr<const IProsodyAnalyzer> IProsodyAnalyzerPtr;
		}
	}
}
