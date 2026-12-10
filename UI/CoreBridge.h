#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The UI's view of Core, free of both Qt and Core headers: UiCoreLib implements these
// interfaces with Core (the application context), the Qt code only sees std types.
// The practice session, the text library and the progress store will be added here as
// the views need them. Everything is called from the UI thread.
namespace LanguageTrainer
{
	namespace ui
	{
		// A language the user can pick to learn.
		struct SLanguageChoice
		{
			std::string id;            // "en-american"
			std::string displayName;   // "English (American)"
		};

		// A microphone or a speaker.
		struct SDeviceChoice
		{
			std::string id;            // saved in the settings
			std::string name;          // for the list
			bool isDefault = false;    // the system default device now
		};

		struct SDeviceTestStatus
		{
			enum class EState
			{
				Idle,
				PlayingTestSound,
				Recording,
				PlayingRecording
			};

			EState state = EState::Idle;
			float level = 0.0f;              // microphone peak since the last call, 0..1
			double seconds = 0.0;            // recording: seconds left; playing: position
			double duration = 0.0;           // length of what is playing
			std::string microphoneError;     // the microphone stopped by itself (unplugged)

			bool hasRecording = false;       // a test recording was made
			double recordedSeconds = 0.0;
			bool recordingSilent = false;    // ... and nothing was heard in it
		};

		// The device settings page: the lists, trying the devices, saving the choice.
		// It works on devices of its own; the application changes only on Save().
		// The methods that open devices throw std::exception with a message for the user.
		class IDeviceSettings
		{
		public:
			virtual ~IDeviceSettings() = default;

			// The devices present now (devices come and go: call again to refresh).
			virtual std::vector<SDeviceChoice> GetMicrophones() = 0;
			virtual std::vector<SDeviceChoice> GetSpeakers() = 0;

			// The saved choice; empty means "the system default".
			virtual std::string GetSavedMicrophoneId() const = 0;
			virtual std::string GetSavedSpeakerId() const = 0;

			// Opens the device for the tests (empty id: the system default). The selected
			// microphone stays open and feeds the level meter.
			virtual void SelectMicrophone(const std::string& id) = 0;
			virtual void SelectSpeaker(const std::string& id) = 0;

			virtual void PlayTestSound() = 0;
			// Records 'seconds', then plays the take back on the selected speaker.
			virtual void StartTestRecording(unsigned seconds) = 0;
			virtual void StopTest() = 0;

			// Poll from a timer (about every 50 ms): moves the test on and returns its state.
			virtual SDeviceTestStatus GetStatus() = 0;

			// Stops the tests, closes the test devices and saves the selected devices; the
			// application's recorder and player switch to them.
			virtual void Save() = 0;
		};

		// Where the models are and how they are installed.
		struct SModelSetup
		{
			std::string root;          // the models folder in use
			std::string defaultRoot;   // the per-user folder used when none is chosen
			unsigned threads = 0;      // model threads; 0: automatic
			bool useGpu = false;       // the language model and speech to text on the graphics card
			std::string gpuName;       // (read only) the card they can use; empty: none in this build or computer

			// Only for a model that has to be converted from its original files:
			bool canConvert = false;   // this installation has the conversion scripts
			std::string python;        // the Python that runs them; empty: found automatically
			std::string seedDir;       // a folder that may already hold the original files; empty: none
		};

		// One model of the catalogue.
		struct SModelChoice
		{
			enum class EInstall
			{
				Download,      // ready files are downloaded
				Convert,       // the originals are downloaded and converted with Python
				Unavailable    // cannot be installed now: 'problem' says why
			};

			std::string id;
			std::string name;
			std::string usedFor;       // "Speech recognition"
			bool needed = false;       // the language being learned uses it
			uint64_t sizeBytes = 0;    // what installing downloads
			bool installed = false;
			EInstall install = EInstall::Download;   // when not installed
			std::string problem;
			std::string path;          // the model's folder
		};

		struct SModelInstallStatus
		{
			enum class EState
			{
				Idle,
				Checking,      // reading what is installed
				Installing
			};

			enum class EResult
			{
				None,
				Succeeded,
				Failed,
				Cancelled
			};

			EState state = EState::Idle;
			bool checked = false;              // 'models' is filled
			uint64_t checkCount = 0;           // changes when 'models' was read again
			std::vector<SModelChoice> models;

			// Installing
			std::string stage;                 // what is being downloaded or converted
			uint64_t done = 0;
			uint64_t total = 0;                // 0: no byte count (converting)
			double bytesPerSecond = 0.0;
			double elapsedSeconds = 0.0;

			std::vector<std::string> log;      // the last lines
			uint64_t logCount = 0;             // lines ever written: append only the new ones

			EResult lastResult = EResult::None;
			std::string error;                 // of the last check or installation
		};

		// The model settings page: the folder, what is installed, installing the rest.
		// Checking and installing run in the background; poll GetStatus() from a timer.
		class IModelSettings
		{
		public:
			virtual ~IModelSettings() = default;

			virtual SModelSetup GetSetup() const = 0;
			// Saves the setup (root equal to defaultRoot, or empty, means "the default").
			// Throws std::exception when a value is invalid or a job is running.
			virtual void ApplySetup(const SModelSetup& setup) = 0;

			virtual bool Refresh() = 0;                                   // false while a job runs
			// Installs these models; an empty list means every model not installed yet.
			virtual bool Install(const std::vector<std::string>& ids) = 0; // false while a job runs
			virtual void Cancel() = 0;                                    // downloaded data is kept
			virtual SModelInstallStatus GetStatus() = 0;
		};

		// ---- Listen, Repeat ---------------------------------------------------------------

		// The colour family a mark or a word is painted in.
		enum class ETone
		{
			Good,
			Warning,
			Bad,
			Neutral
		};

		struct SPracticeWord
		{
			std::string word;
			ETone tone = ETone::Neutral;
			std::string expected;      // its phones, "h ə l oʊ"
			std::string heard;
			bool canPlay = false;      // IPracticeSession::PlayWord: its place in the recording is known
		};

		// A phone to practise, with a word that has it.
		struct SPracticeWorkOn
		{
			std::string phone;
			std::string exampleWord;   // may be empty
		};

		// One scored take.
		struct SPracticeResult
		{
			uint64_t id = 0;           // 0: there is none
			std::string phrase;
			bool scored = false;       // false: no recognizer model, the take was only recorded
			std::string mark;          // "4+" or "87"
			std::string verdict;       // "Good", "Needs work"
			ETone tone = ETone::Neutral;
			bool passed = false;
			std::vector<SPracticeWord> words;
			std::string expected;      // all phones of the phrase
			std::string heard;
			std::vector<SPracticeWorkOn> workOn;
		};

		struct SPracticeHistoryRow
		{
			enum class ETrend { None, Up, Same, Down };   // against the earlier take of the phrase

			std::string phrase;
			std::string mark;          // empty: not scored
			ETone tone = ETone::Neutral;
			ETrend trend = ETrend::None;
			std::string note;          // a take that failed: why
		};

		struct SPracticeStatus
		{
			enum class EState
			{
				Loading,          // the models are loading (stage, progress)
				NoPhrase,         // waiting for the first phrase
				Preparing,        // the next phrase is being made and spoken
				Ready,
				PlayingPrompt,
				Recording,
				PlayingTake,
				Analyzing,
				Error             // the models could not be loaded (error); Reload()
			};

			EState state = EState::Loading;
			uint64_t phraseId = 0;             // changes with each new phrase; 0: none yet
			std::string phrase;

			float level = 0.0f;                // microphone, 0..1, while recording
			double recordingSeconds = 0.0;
			bool speechHeard = false;

			std::string stage;                 // while Loading
			double progress = 0.0;             // 0..1
			std::string message;               // the last notice ("The recording is too short")
			uint64_t messageId = 0;            // changes with each notice
			std::string error;                 // state Error

			bool canNext = false;
			bool canListen = false;
			bool canRecord = false;
			bool canStop = false;
			bool canPlayTake = false;

			bool scoring = true;               // false: takes are recorded but not scored
			bool speaking = true;              // false: phrases are not spoken (no voice model)
			std::vector<std::string> notices;  // what is missing, for the user

			uint64_t resultId = 0;             // GetResult() changed when this did; 0: no result shown
			uint64_t historyRevision = 0;      // GetHistory() changed when this did

			uint32_t phrases = 0;              // phrases scored in this session
			double average = 0.0;              // mean of each phrase's best mark
			double maximum = 100.0;            // 5 (grades) or 100
		};

		// A voice that can speak the phrases.
		struct SVoiceChoice
		{
			std::string id;            // "af_heart"
			std::string name;          // "Heart (US female)"
		};

		// The Listen, Repeat exercise: the phrases of the user's text are spoken one by one,
		// the user repeats each and gets a score. Commands return at once (false: not possible
		// now) and run in the background; poll GetStatus() from a timer (about every 50 ms).
		// One exists at a time: it holds the microphone and the speaker.
		class IPracticeSession
		{
		public:
			virtual ~IPracticeSession() = default;

			// The practice text; kept between runs. A new text starts from its first sentence.
			virtual std::string GetText() const = 0;
			virtual bool SetText(const std::string& text) = 0;

			// The voices of the language; empty until the voice model is loaded (or without one).
			virtual std::vector<SVoiceChoice> GetVoices() = 0;
			virtual std::string GetVoiceId() const = 0;
			// Saved for the language; the current phrase is spoken again in the new voice.
			// Throw std::exception when the value is invalid or cannot be saved.
			virtual void SetVoice(const std::string& id) = 0;
			// How fast the phrases are played: 0.7 .. 1.4, 1 is the voice's own pace. Saved.
			virtual double GetSpeed() const = 0;
			virtual void SetSpeed(double speed) = 0;

			virtual bool NextPhrase() = 0;                       // the text's next sentence
			virtual bool PracticePhrase(const std::string& phrase) = 0;   // this one (again)
			virtual bool Listen(bool slowly) = 0;                // the phrase
			virtual bool SpeakWord(const std::string& word) = 0; // one word, slowly
			virtual bool Record() = 0;
			virtual bool Stop() = 0;                             // the recording (it is scored) or what plays
			virtual bool PlayTake() = 0;                         // the last recording
			// The word of the result shown (an index into SPracticeResult::words) as the user
			// said it: that stretch of the recording. False when its place is not known.
			virtual bool PlayWord(size_t index) = 0;
			virtual bool Reload() = 0;                           // after state Error

			virtual SPracticeStatus GetStatus() = 0;
			virtual SPracticeResult GetResult() = 0;             // of the take shown (id 0: none)
			virtual std::vector<SPracticeHistoryRow> GetHistory() = 0;   // oldest first
		};

		// ---- Dictation --------------------------------------------------------------------

		struct SDictationSetup
		{
			enum class EPause { Short, Normal, Long };   // the time to write a part down

			double speed = 1.0;            // Listen: 0.5 .. 2
			double dictationSpeed = 0.7;   // the parts being dictated: 0.5 .. 2
			unsigned partWords = 3;        // the words said at a time, at most: 2 .. 12
			unsigned repeats = 1;          // each part is said this many times: 1 .. 5
			EPause pause = EPause::Normal;
			bool speakPunctuation = true;  // "comma", "full stop", "open bracket"
			double wordPause = 0.0;        // every word by itself, with this silence after it: 0 .. 5; 0: off
			bool canSpeakPunctuation = false;   // (read only) the language's mark names are known
		};

		struct SDictationStatus
		{
			enum class EState
			{
				Idle,
				Preparing,     // the voice model loads, or the next sentence is not ready yet
				Speaking,
				Pausing        // the time to write
			};

			EState state = EState::Idle;
			bool dictating = false;        // false: plain listening
			unsigned sentence = 0;         // 1-based; 0 before the first
			unsigned sentenceCount = 0;
			unsigned part = 0;             // of the sentence, 1-based; 0: the sentence is read whole
			unsigned partCount = 0;
			unsigned repeat = 0;           // 1-based
			unsigned repeats = 0;
			bool finished = false;         // the last reading reached the end of the text
			std::string error;             // the last reading failed: why
			std::vector<std::string> notices;   // what is missing, for the user
		};

		// The Dictation exercise: the user's text is read aloud - straight through (Listen),
		// or as a dictation: a few words at a time, slowly, then a long pause to write them,
		// the punctuation marks said by name. Reading runs in the background; poll GetStatus() from a timer.
		class IDictation
		{
		public:
			virtual ~IDictation() = default;

			virtual std::string GetText() const = 0;             // the text read last; kept between runs

			// The voices of the language; empty until the voice model is loaded (or without one).
			virtual std::vector<SVoiceChoice> GetVoices() = 0;
			virtual std::string GetVoiceId() const = 0;
			// Saved; used from the next reading. Throw std::exception when a value is invalid.
			virtual void SetVoice(const std::string& id) = 0;
			virtual SDictationSetup GetSetup() const = 0;
			virtual void SetSetup(const SDictationSetup& setup) = 0;

			// Start reading 'text' from its beginning (what was being read stops).
			// False when the text has no sentences.
			virtual bool Listen(const std::string& text) = 0;
			virtual bool Dictate(const std::string& text) = 0;
			virtual void Stop() = 0;

			virtual SDictationStatus GetStatus() = 0;
		};

		// ---- Retelling --------------------------------------------------------------------

		// How a retelling is judged.
		enum class ERetellingCheck
		{
			KeyWords,        // which key words of the text were said: fast, needs no extra model
			LanguageModel    // the key words, and written feedback from a local language model
		};

		// One sentence of the text, and how much of it the retelling has.
		struct SRetellingSentence
		{
			enum class EState { Covered, Partly, Missed };

			std::string text;
			EState state = EState::Missed;
			unsigned percent = 0;                   // of its key words that were said
			std::vector<std::string> missedWords;   // its key words that were not
		};

		struct SRetellingResult
		{
			enum class EOrder { Unknown, InOrder, Mixed };

			uint64_t id = 0;               // 0: there is none
			unsigned score = 0;            // 0..100: the share of the text's key words that were said
			std::string verdict;           // "Good"
			ETone tone = ETone::Neutral;
			std::string transcript;        // what was heard
			std::vector<SRetellingSentence> sentences;
			unsigned covered = 0;          // sentences
			unsigned partly = 0;
			unsigned missed = 0;
			double seconds = 0.0;          // the length of the recording
			unsigned wordsSpoken = 0;
			unsigned wordsPerMinute = 0;
			unsigned ownWordsPercent = 0;  // of the retelling's key words that are not from the text
			EOrder order = EOrder::Unknown;

			// The language model's feedback (check LanguageModel). It understands other words
			// for the same thing and notices changed facts, but it is a model's opinion.
			bool feedbackAsked = false;
			std::string feedbackProblem;            // asked, and there is none: why
			int feedbackScore = -1;                 // 0..100: content told correctly; -1: not given
			std::string feedbackSummary;
			std::vector<std::string> feedbackMissing;    // important points left out
			std::vector<std::string> feedbackWrong;      // facts told differently
			std::vector<std::string> feedbackLanguage;   // grammar and word choice
		};

		struct SRetellingStatus
		{
			enum class EState
			{
				Idle,
				ReadingText,      // the text is read aloud
				Recording,
				Judging,          // the recording is turned into text and compared (stage, progress)
				PlayingTake
			};

			EState state = EState::Idle;
			float level = 0.0f;                // microphone, 0..1, while recording
			double recordingSeconds = 0.0;
			bool speechHeard = false;
			std::string stage;                 // while Judging
			double progress = 0.0;             // 0..1; 0 when unknown
			double stageSeconds = 0.0;         // how long the stage has been running
			unsigned step = 0;                 // while Judging: 1 the speech into text, 2 the feedback
			unsigned steps = 0;                // 1, or 2 when the language model is asked too

			std::string message;               // the last notice or error
			bool messageIsError = false;
			uint64_t messageId = 0;            // changes with each message

			bool canListen = false;
			bool canRecord = false;
			bool canStop = false;
			bool canPlayTake = false;

			uint64_t resultId = 0;             // GetResult() changed when this did; 0: no result yet
			std::vector<std::string> notices;  // what is missing, for the user
		};

		// The Retelling exercise: the user reads (or hears) a text, then tells it in their own
		// words. The recording is turned into text and compared with the original: which
		// sentences and key words were told. Commands return at once (false: not possible
		// now); poll GetStatus() from a timer. It holds a microphone while it is open.
		class IRetelling
		{
		public:
			virtual ~IRetelling() = default;

			// The text to retell; kept between runs.
			virtual std::string GetText() const = 0;
			virtual void SetText(const std::string& text) = 0;

			// How the next retelling is judged; saved.
			virtual ERetellingCheck GetCheck() const = 0;
			virtual void SetCheck(ERetellingCheck check) = 0;

			virtual bool Listen() = 0;      // the text read aloud, in the language's voice
			virtual bool Record() = 0;
			virtual bool Stop() = 0;        // the reading, the recording (it is judged), the judging or the playback
			virtual bool PlayTake() = 0;    // the last recording

			virtual SRetellingStatus GetStatus() = 0;
			virtual SRetellingResult GetResult() = 0;   // of the last judged retelling (id 0: none)
		};

		// The application's Core: one per process, created in main().
		class IAppBridge
		{
		public:
			virtual ~IAppBridge() = default;

			virtual std::vector<SLanguageChoice> GetLanguages() const = 0;
			virtual std::string GetLanguageId() const = 0;        // the language being learned
			virtual void SetLanguage(const std::string& id) = 0;   // saved; throws std::exception

			// False on a platform without an audio backend: there is nothing to set up.
			virtual bool HasAudio() const = 0;
			// A new device settings page. Throws std::exception without an audio backend.
			virtual std::unique_ptr<IDeviceSettings> OpenDeviceSettings() = 0;

			// A new model settings page.
			virtual std::unique_ptr<IModelSettings> OpenModelSettings() = 0;

			// Starts the Listen, Repeat exercise for the language being learned and loads its
			// models in the background. Destroy the previous one first.
			// Throws std::exception with a message for the user (no microphone, no speaker).
			virtual std::unique_ptr<IPracticeSession> OpenPractice() = 0;

			// The Dictation exercise for the language being learned.
			// Throws std::exception with a message for the user (no speaker).
			virtual std::unique_ptr<IDictation> OpenDictation() = 0;

			// The Retelling exercise for the language being learned.
			// Throws std::exception with a message for the user (no microphone, no speaker).
			virtual std::unique_ptr<IRetelling> OpenRetelling() = 0;

			// "Microphone: X   Speaker: Y" - the devices in use, for the status bar.
			virtual std::string DescribeDevices() const = 0;
			// A problem found at start (a damaged settings file); empty when there is none.
			virtual std::string GetStartupNotice() const = 0;
		};

		// Loads the settings and opens the devices. Throws std::exception when the
		// application's data folder cannot be created.
		std::unique_ptr<IAppBridge> CreateAppBridge();
	}
}
