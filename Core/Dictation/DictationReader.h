#pragma once

#include "Core/Audio/Player.h"
#include "Core/Common/Language.h"
#include "Core/Tts/SpeechSynthesizer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace dictation
		{
			// How a text is read.
			enum class EReadMode
			{
				Listen,      // sentence after sentence, at the usual pace
				Dictation    // the parts of each sentence slowly, repeated, with pauses to write
			};

			// The time left to write a part down, relative to how long the part is.
			enum class EPause
			{
				Short,
				Normal,
				Long
			};

			const char* ToString(EPause pause);                       // "short" / "normal" / "long"
			bool ParsePause(const std::string& name, EPause& pause);  // false: unknown name

			struct SDictationOptions
			{
				double speed = 1.0;             // Listen, and a sentence read whole: speech rate, 0.5 .. 2

				// The defaults follow recorded dictations for learners: a few words at a time,
				// said once, fluently but slowly; a long pause to write them; then the next
				// few. A punctuation mark is named after the pause of the words before it.
				double dictationSpeed = 0.7;    // the parts of a dictation, 0.5 .. 2
				uint32_t repeats = 1;           // each part is said this many times, 1 .. 5
				EPause pause = EPause::Normal;  // the time to write a part: about 2 s a word when Normal
				uint32_t partWords = 3;         // the longest part, in words, 2 .. 12
				bool speakPunctuation = true;   // "comma", "full stop", "open bracket"; only in languages
				                                // whose mark names are known (CanSpeakPunctuation)

				// A stricter way: every word by itself with this silence after it.
				double wordPause = 0.0;         // seconds, 0 .. 5; 0: a part is said in one go

				bool sentenceFirst = false;     // read a sentence whole, at 'speed', before dictating its parts
			};

			// Throws CommonLib::CExcBase when a value is out of range.
			void Validate(const SDictationOptions& options);

			// The parts a sentence is dictated in: split at , ; : and dashes, then pieces of at
			// most 'maxWords' words of about equal length. A one-word piece joins its neighbour.
			// The parts joined with spaces give the sentence's words back.
			std::vector<std::string> SplitParts(const std::string& sentence, uint32_t maxWords);

			// Whether the punctuation marks have spoken names in this language (English, Czech).
			bool CanSpeakPunctuation(const common::SLanguageProfile& language);

			// One thing said in a row: a word, a run of words, or the name of a punctuation mark.
			struct SSpokenPiece
			{
				std::string text;            // what the synthesizer is given
				bool punctuation = false;    // the name of a mark ("comma")

				bool operator==(const SSpokenPiece& other) const { return text == other.text && punctuation == other.punctuation; }
			};

			// How one part (of SplitParts) is said. With wordPause every word is a piece of its
			// own, else the words up to the next spoken mark are one piece. With speakPunctuation
			// the marks around the words (, . ? ! ; : ... brackets, double quotes, dashes) become
			// pieces with the mark's name and the words lose them; marks inside a word (don't,
			// well-known, 3.5) stay. 'quoteOpen' carries the state of straight double quotes
			// from part to part: start a text with false.
			std::vector<SSpokenPiece> PlanPart(const std::string& part, const SDictationOptions& options,
				const common::SLanguageProfile& language, bool& quoteOpen);

			struct SReaderConfig
			{
				common::SLanguageProfilePtr language;   // required
				std::string voice;                      // empty: language->ttsVoice
				SDictationOptions options;
				double pauseScale = 1.0;                // tests: 0 removes the pauses
			};

			enum class EReaderState
			{
				Idle,
				Preparing,   // waiting for the speech (the model loads, a sentence is synthesized)
				Speaking,
				Pausing      // the time to write
			};

			struct SReaderStatus
			{
				EReaderState state = EReaderState::Idle;
				EReadMode mode = EReadMode::Listen;
				uint32_t sentence = 0;         // 1-based; 0 before the first
				uint32_t sentenceCount = 0;
				uint32_t part = 0;             // 1-based; 0: the sentence is read whole
				uint32_t partCount = 0;
				uint32_t repeat = 0;           // 1-based
				uint32_t repeats = 0;
				bool finished = false;         // the last reading reached the end of the text
				std::string error;             // the last reading failed: why
				uint64_t revision = 0;         // changes whenever anything above changes
			};

			// Reads texts aloud on its own threads. All methods may be called from any thread.
			class IDictationReader
			{
			public:
				virtual ~IDictationReader() = default;

				// Used from the next Start().
				virtual void SetConfig(const SReaderConfig& config) = 0;
				virtual SReaderConfig GetConfig() const = 0;

				// Stops what is being read and starts 'text' from its beginning.
				// Returns false when the text has no sentences.
				virtual bool Start(const std::string& text, EReadMode mode) = 0;
				virtual void Stop() = 0;

				virtual SReaderStatus GetStatus() const = 0;
			};

			typedef std::shared_ptr<IDictationReader> IDictationReaderPtr;

			// The synthesizer is asked from the factory when a reading starts (it may load then).
			// Throws CommonLib::CExcBase when something required is missing.
			IDictationReaderPtr CreateDictationReader(const tts::ISpeechSynthesizerFactoryPtr& synthesizerFactory,
				const audio::IAudioPlayerPtr& player, const SReaderConfig& config);
		}
	}
}
