#pragma once

// The application context: the one object that owns what the whole app shares - the
// settings, the paths, the audio devices, the model store and the loaded models - and
// hands them to the exercises. Created once in main() and passed on; it is not a global,
// so tests build one from fakes (SAppContextConfig). No Qt here: the UI reaches it through
// UiCoreLib.
//
// It owns and connects; it has little logic of its own. The practice loop stays in
// Session, scoring in Scoring, downloads in Downloader.

#include "Core/Asr/PhonemeRecognizer.h"
#include "Core/Audio/AudioDeviceFactory.h"
#include "Core/Audio/Player.h"
#include "Core/Audio/Recorder.h"
#include "Core/Common/Language.h"
#include "Core/Dictation/DictationReader.h"
#include "Core/Llm/LlamaLanguageModel.h"
#include "Core/Retelling/RetellingSession.h"
#include "Core/Models/ModelStore.h"
#include "Core/Phonetics/Phonemizer.h"
#include "Core/Session/TrainingSession.h"
#include "Core/Tts/SpeechSynthesizer.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			// ---- settings ------------------------------------------------------------------
			// Typed groups, read and replaced whole: Get...() returns a copy, Set...() validates,
			// stores, saves the settings file and tells the listeners. A new setting is a new
			// member with a default; old settings files keep loading (missing keys = defaults).

			struct SAudioSettings
			{
				std::string microphoneId;            // empty, or not present any more: the system default
				std::string speakerId;
				audio::SRecorderParams recorder;     // silence timeout, longest take, normalization
			};

			// What the user chose for one language to learn.
			struct SLanguageSettings
			{
				std::string voice;                   // empty: the language's default voice
				bool randomVoice = false;            // another voice of the accent for each phrase
				double promptSpeed = 1.0;            // 0.7 .. 1.4
				uint32_t level = 3;                  // 0 .. 5, phrase generation
				std::string translationTarget;       // FLORES-200 code; empty: no translation
			};

			struct SLearningSettings
			{
				std::string languageId;              // "en-american"; empty: the registry's default
				std::map<std::string, SLanguageSettings> languages;   // by language id
				bool autoPlayPrompt = true;          // speak each new phrase
				bool playBackTake = true;            // play a take back before scoring it
				dictation::SDictationOptions dictation;   // how texts are read and dictated
				// How a retelling is judged: by key words, or also by the language model.
				retelling::ERetellingCheck retellingCheck = retelling::ERetellingCheck::KeyWords;
			};

			struct SModelSettings
			{
				std::string root;                    // where models are installed; empty: SAppPaths::modelsDir
				// The language model and speech to text on the graphics card (the other models
				// stay on the CPU). Used when the engines can (IAppContext::GetGpuName()).
				bool gpu = false;
				asr::EExecutionProvider provider = asr::EExecutionProvider::Cpu;
				uint32_t threads = 0;                // 0: the runtime's default

				// Installing a model that is built from its original files (no ready files are
				// published for it yet): the Python that runs the conversion script, and a
				// folder that may already hold the originals (a Hugging Face snapshot).
				std::string python;                  // empty: <toolsDir>/.venv-export, else "python" from PATH
				std::string seedDir;                 // empty: none
			};

			enum class ESettingsGroup
			{
				Audio,
				Learning,
				Models
			};

			// ---- paths ---------------------------------------------------------------------

			// Where things are. Nothing else in the app builds a path from the exe or the
			// source tree.
			struct SAppPaths
			{
				// Read-only, shipped with the app (next to the exe, or ../share/languagetrainer).
				std::string resourceDir;             // languages/, calibration/, misaki-data/, espeak-ng-data/
				std::string espeakLibrary;           // espeak-ng.dll / libespeak-ng.so
				// The model conversion scripts (export_wav2vec2.py); empty when the app has
				// none: models that need converting cannot be installed then.
				std::string toolsDir;

				// Per user, writable (%LOCALAPPDATA%\LanguageTrainer, ~/.local/share/languagetrainer).
				std::string dataDir;
				std::string settingsFile;            // <dataDir>/settings.json
				std::string modelsDir;               // <dataDir>/models (SModelSettings::root overrides)
				std::string databaseFile;            // <dataDir>/progress.db (texts, attempts)
				std::string recordingsDir;           // <dataDir>/recordings
			};

			// The paths of an installed app (or of a build tree: resources next to the exe).
			// The data folder can be moved with the environment variable LANGUAGETRAINER_DATA.
			SAppPaths GetDefaultAppPaths();

			// ---- models in memory ----------------------------------------------------------

			// The loaded models are shared by every exercise and loaded once, in the
			// background. The recognizer serves all languages; the synthesizer belongs to
			// the current language and is replaced when the language changes.
			enum class EResource
			{
				Recognizer,     // speech -> phones (wav2vec2)
				Synthesizer     // text -> speech for the current language (Kokoro, Supertonic)
			};

			enum class EResourceState
			{
				NotInstalled,   // its model is not on disk: install it through GetModelStore()
				Installed,      // on disk, not loaded
				Loading,        // stage / progress say how far
				Ready,
				Failed          // error says why; LoadResources() tries again
			};

			struct SResourceStatus
			{
				EResourceState state = EResourceState::NotInstalled;
				std::string modelId;                 // catalogue id: "wav2vec2-phoneme", "kokoro-en"
				std::string stage;                   // while Loading
				double progress = 0.0;               // 0..1 of the stage
				std::string error;                   // state Failed
			};

			struct SContextStatus
			{
				std::string languageId;              // the language the resources are (being) loaded for
				SResourceStatus recognizer;
				SResourceStatus synthesizer;
				std::string settingsProblem;         // the settings file was damaged: what, once (else empty)
				uint64_t revision = 0;               // changes whenever anything above changes

				bool IsReady() const
				{
					return recognizer.state == EResourceState::Ready && synthesizer.state == EResourceState::Ready;
				}
			};

			// ---- events --------------------------------------------------------------------

			// Called on the thread that made the change (a Set...() caller) or on a context
			// worker thread (loading); a UI posts to its own thread. Must not block.
			class IAppContextListener
			{
			public:
				virtual ~IAppContextListener() = default;

				virtual void OnSettingsChanged(ESettingsGroup group) = 0;
				virtual void OnResourcesChanged() = 0;     // GetStatus() changed
			};

			// ---- the context ---------------------------------------------------------------

			// All methods may be called from any thread.
			class IAppContext
			{
			public:
				virtual ~IAppContext() = default;

				virtual void AddListener(IAppContextListener* listener) = 0;
				virtual void RemoveListener(IAppContextListener* listener) = 0;

				// -- paths and settings --
				virtual SAppPaths GetPaths() const = 0;

				virtual SAudioSettings GetAudioSettings() const = 0;
				virtual SLearningSettings GetLearningSettings() const = 0;
				virtual SModelSettings GetModelSettings() const = 0;

				// Store, save and notify. Applying is the context's job: new audio settings
				// re-bind the recorder and the player (between takes), a new language starts
				// loading its synthesizer, a new models root re-opens the model store.
				// Throw CommonLib::CExcBase when a value is invalid or the file cannot be written.
				virtual void SetAudioSettings(const SAudioSettings& settings) = 0;
				virtual void SetLearningSettings(const SLearningSettings& settings) = 0;
				virtual void SetModelSettings(const SModelSettings& settings) = 0;

				// -- languages --
				virtual common::ILanguageRegistryPtr GetLanguages() const = 0;
				virtual common::SLanguageProfilePtr GetLanguage() const = 0;    // the one being learned
				// The current language's settings (defaults when the user never changed them).
				virtual SLanguageSettings GetLanguageSettings() const = 0;

				// -- audio: one device factory, one recorder, one player for the whole app --
				// The factory is null on a platform without an audio backend. The recorder and
				// the player always exist; without a microphone or speaker they have no device
				// (Start() / Play() throw) until one appears and the settings are set again.
				virtual audio::IAudioDeviceFactoryPtr GetDeviceFactory() const = 0;
				virtual audio::IRecorderPtr GetRecorder() const = 0;            // follows SAudioSettings
				virtual audio::IAudioPlayerPtr GetPlayer() const = 0;

				// -- models on disk --
				virtual models::IModelStorePtr GetModelStore() const = 0;
				// The catalogue ids a language needs (recognizer + its synthesizer); what the
				// first-run screen offers to download. Unknown language: empty.
				virtual std::vector<std::string> GetModelsFor(const std::string& languageId) const = 0;

				// -- models in memory --
				virtual SContextStatus GetStatus() const = 0;
				// Starts loading what the current language needs and is installed, on a
				// worker thread. Returns false when everything is loaded or already loading.
				virtual bool LoadResources() = 0;
				// The voices of the current language's synthesizer (empty until it is Ready).
				virtual std::vector<tts::SVoice> GetVoices() const = 0;
				// The reference phonemizer of the current language (espeak-ng); null when
				// espeak-ng is missing.
				virtual phonetics::IPhonemizerPtr GetPhonemizer() const = 0;

				// -- exercises --
				// A Listen, Repeat session wired to the shared recorder, player and models and
				// configured from the settings (language, voice, speed, play-back). It reuses
				// the loaded models, and loads them through the context when they are not yet.
				// Without an installed recognizer model the session accepts takes unscored;
				// without a synthesizer it has no spoken prompts.
				// One session uses the recorder at a time: destroy the previous one first.
				// Throws CommonLib::CExcBase when there is no microphone or speaker.
				virtual session::ITrainingSessionPtr CreateTrainingSession() = 0;

				// A reader for the Dictation exercise: the current language and its voice, the
				// dictation settings, the shared player and synthesizer (loaded when a reading
				// starts, if it is not yet). It plays on the same speaker as the sessions: stop
				// one before the other speaks.
				virtual dictation::IDictationReaderPtr CreateDictationReader() = 0;

				// The Retelling exercise for the current language: a recorder of its own on the
				// settings' microphone (the sessions keep theirs), the shared player, and the
				// shared speech-to-text engine, loaded when the first retelling is judged.
				// Throws CommonLib::CExcBase when there is no microphone or no speaker.
				virtual retelling::IRetellingSessionPtr CreateRetellingSession() = 0;

				// Why retellings cannot be turned into text now, in words for the user (the model
				// is not installed, the build has no engine, no model for the language); empty
				// when they can.
				virtual std::string GetSpeechToTextProblem() const = 0;

				// The same for the language model that writes feedback (it is loaded when the
				// first feedback is asked for, and shared).
				virtual std::string GetLanguageModelProblem() const = 0;

				// The graphics card the language model and speech to text can run on (see
				// SModelSettings::gpu); empty when this build or this computer has none for them.
				virtual std::string GetGpuName() const = 0;
			};

			typedef std::shared_ptr<IAppContext> IAppContextPtr;

			// What a context is built from. Everything null or empty takes the real thing;
			// tests pass fakes.
			struct SAppContextConfig
			{
				SAppPaths paths;                                    // empty members: GetDefaultAppPaths()
				bool saveSettings = true;                           // false: settings live in memory only (tests)

				audio::IAudioDeviceFactoryPtr deviceFactory;        // null: the platform's (WASAPI, ...)
				// Null: created by the context and bound to the devices of SAudioSettings.
				// Given ones are used as they are (the settings' device ids do not re-bind them).
				audio::IRecorderPtr recorder;
				audio::IAudioPlayerPtr player;
				common::ILanguageRegistryPtr languages;             // null: <resourceDir>/languages
				models::IModelStorePtr modelStore;                  // null: local store over the default catalogue
				asr::IPhonemeRecognizerFactoryPtr recognizerFactory;    // null: ONNX Runtime
				tts::ISpeechSynthesizerFactoryPtr synthesizerFactory;   // null: by SLanguageProfile::ttsBackend
				phonetics::IPhonemizerFactoryPtr phonemizerFactory;     // null: espeak-ng
				stt::ISpeechToTextFactoryPtr speechToTextFactory;       // null: whisper.cpp (when it is in the build)
				llm::ILanguageModelFactoryPtr languageModelFactory;     // null: llama.cpp (when it is in the build)
			};

			// Loads the settings (a missing or damaged file gives the defaults) and opens the
			// devices and the model store. Loads no model: call LoadResources().
			// Throws CommonLib::CExcBase when the data folder cannot be created.
			IAppContextPtr CreateAppContext(const SAppContextConfig& config = SAppContextConfig());
		}
	}
}
