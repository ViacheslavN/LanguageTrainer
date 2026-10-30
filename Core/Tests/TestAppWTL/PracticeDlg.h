#pragma once

#include "resource.h"
#include "AudioSettings.h"
#include "RecognitionController.h"
#include "TtsController.h"

#include "Core/Audio/AudioDeviceFactory.h"
#include "Core/Audio/AudioPlayerFactory.h"
#include "Core/Audio/RecorderFactory.h"
#include "Core/Llm/SourceTextPhraseSource.h"
#include "Core/Phonetics/EspeakPhonemizer.h"
#include "Core/Session/TrainingSession.h"
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
#include "Core/Asr/OnnxPhonemeRecognizerFactory.h"
#include "Core/Tts/KokoroSynthesizer.h"
#endif

#include <atomic>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <map>
#include <mutex>
#include <stdexcept>

namespace LanguageTrainer
{
	namespace testapp
	{
		namespace practice
		{
			// The recognizer the app already loaded (Settings), so the practice window does not
			// load wav2vec2 (1.2 GB) a second time; otherwise the real factory.
			class CSharedRecognizerFactory final : public core::asr::IPhonemeRecognizerFactory
			{
			public:
				CSharedRecognizerFactory(core::asr::IPhonemeRecognizerFactoryPtr factory, core::asr::IPhonemeRecognizerPtr loaded)
					: m_factory(std::move(factory)), m_loaded(std::move(loaded)) {}

				std::vector<core::asr::EExecutionProvider> GetAvailableProviders() const override
				{
					return m_factory->GetAvailableProviders();
				}

				core::asr::IPhonemeRecognizerPtr CreateRecognizer(const core::asr::SRecognizerConfig& config) override
				{
					return m_loaded ? m_loaded : m_factory->CreateRecognizer(config);
				}

			private:
				core::asr::IPhonemeRecognizerFactoryPtr m_factory;
				core::asr::IPhonemeRecognizerPtr m_loaded;
			};

			// The same for Kokoro: the settings dialog's synthesizers when loaded. Without Kokoro
			// (not downloaded) it returns null, so the practice runs without spoken prompts
			// (and scores with the calibrated anchor); GetError() says why.
			class CSharedSynthesizerFactory final : public core::tts::ISpeechSynthesizerFactory
			{
			public:
				CSharedSynthesizerFactory(core::tts::ISpeechSynthesizerFactoryPtr factory,
					core::tts::ISpeechSynthesizerPtr american, core::tts::ISpeechSynthesizerPtr british)
					: m_factory(std::move(factory)), m_american(std::move(american)), m_british(std::move(british)) {}

				core::tts::ISpeechSynthesizerPtr CreateSynthesizer(const core::common::SLanguageProfile& language,
					core::common::IProgressListener* progress) override
				{
					const core::tts::ISpeechSynthesizerPtr loaded = language.espeakVoice == "en-gb" ? m_british : m_american;
					if (loaded)
						return loaded;
					try
					{
						core::tts::ISpeechSynthesizerPtr synthesizer = m_factory->CreateSynthesizer(language, progress);
						SetError(std::string());
						return synthesizer;
					}
					catch (const std::exception& exc)
					{
						SetError(exc.what());
						return nullptr;
					}
				}

				std::string GetError()
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_error;
				}

			private:
				void SetError(const std::string& error)
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					m_error = error;
				}

				std::mutex m_mutex;
				std::string m_error;
				core::tts::ISpeechSynthesizerFactoryPtr m_factory;
				core::tts::ISpeechSynthesizerPtr m_american;
				core::tts::ISpeechSynthesizerPtr m_british;
			};

			inline core::common::SLanguageProfilePtr EnglishProfile(bool british)
			{
				auto language = std::make_shared<core::common::SLanguageProfile>();
				language->id = british ? "en-british" : "en-american";
				language->languageCode = "en";
				language->displayName = british ? "English (British)" : "English (American)";
				language->espeakVoice = british ? "en-gb" : "en-us";
				language->ttsVoice = british ? "bf_emma" : "af_heart";
				language->ttsBackend = "kokoro";
				language->translationCode = "eng_Latn";
				language->calibrated = true;   // the built-in English calibration
				return language;
			}

			const wchar_t* const SampleText =
				L"The weather is lovely today. I would like a cup of coffee, please. "
				L"She sells seashells by the seashore. Could you tell me the way to the station? "
				L"Thirty-three thousand people think this is three times better.";
		}

		// Practice > Practice...: the practice loop of Core/Session with the real devices and
		// models - the phrases of a text, Kokoro speaking them, recording, the score, history.
		// Enter records / stops; Esc stops what runs (closes when nothing does).
		class CPracticeDlg : public CDialogImpl<CPracticeDlg>, private core::session::ISessionListener
		{
		public:
			enum { IDD = IDD_PRACTICE };

			// recognition / tts: their loaded models are shared when there are any (may be null).
			CPracticeDlg(core::audio::IAudioDeviceFactoryPtr deviceFactory, CRecognitionController* recognition,
				CTtsController* tts, const std::string& asrModelPath, const SAudioSettings& settings)
				: m_deviceFactory(std::move(deviceFactory))
				, m_recognition(recognition)
				, m_tts(tts)
				, m_asrModelPath(asrModelPath)
				, m_settings(settings)
				, m_american(practice::EnglishProfile(false))
				, m_british(practice::EnglishProfile(true))
			{
			}

			const SAudioSettings& GetSettings() const { return m_settings; }

			BEGIN_MSG_MAP(CPracticeDlg)
				MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
				MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
				MESSAGE_HANDLER(WM_TIMER, OnTimer)
				MESSAGE_HANDLER(WM_SESSION_CHANGED, OnSessionChangedMessage)
				MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColorStatic)
				COMMAND_ID_HANDLER(IDC_PR_NEXT, OnNext)
				COMMAND_ID_HANDLER(IDC_PR_LISTEN, OnListen)
				COMMAND_ID_HANDLER(IDC_PR_SLOW, OnListenSlowly)
				COMMAND_ID_HANDLER(IDC_PR_RECORD, OnRecord)
				COMMAND_ID_HANDLER(IDC_PR_MYTAKE, OnMyTake)
				COMMAND_ID_HANDLER(IDC_PR_SELFTEST, OnSelfTest)
				COMMAND_ID_HANDLER(IDC_PR_STOP, OnStop)
				COMMAND_ID_HANDLER(IDC_PR_SAYWORD, OnSayWord)
				COMMAND_RANGE_HANDLER(IDC_PR_EXAMPLE1, IDC_PR_EXAMPLE3, OnExample)
				COMMAND_ID_HANDLER(IDC_PR_RETRY, OnRetry)
				COMMAND_ID_HANDLER(IDC_PR_CLOSE, OnClose)
				COMMAND_ID_HANDLER(IDCANCEL, OnEscape)
				COMMAND_HANDLER(IDC_PR_TEXT, EN_CHANGE, OnOptionChanged)
				COMMAND_HANDLER(IDC_PR_VOICE, CBN_SELCHANGE, OnOptionChanged)
				COMMAND_HANDLER(IDC_PR_SPEED, CBN_SELCHANGE, OnOptionChanged)
				COMMAND_HANDLER(IDC_PR_PLAYBACK, BN_CLICKED, OnOptionChanged)
				COMMAND_HANDLER(IDC_PR_RANDOM, BN_CLICKED, OnOptionChanged)
				NOTIFY_HANDLER(IDC_PR_HISTORY, NM_DBLCLK, OnHistoryDoubleClick)
			END_MSG_MAP()

		private:
			typedef core::session::ESessionState EState;
			typedef core::session::EPlayback EPlayback;

			enum
			{
				WM_SESSION_CHANGED = WM_APP + 21,
				TimerId = 1,
				TimerMs = 200,      // a safety net; the session notifies every change
				MeterRange = 1000
			};

			// ---- setup -----------------------------------------------------------------------

			LRESULT OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/)
			{
				CreateFonts();
				m_meter.Attach(GetDlgItem(IDC_PR_METER));
				m_meter.SetRange32(0, MeterRange);
				m_voiceCombo.Attach(GetDlgItem(IDC_PR_VOICE));
				m_speedCombo.Attach(GetDlgItem(IDC_PR_SPEED));
				m_wordCombo.Attach(GetDlgItem(IDC_PR_WORD));
				m_history.Attach(GetDlgItem(IDC_PR_HISTORY));
				m_history.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
				m_history.InsertColumn(0, L"#", LVCFMT_RIGHT, 30);
				m_history.InsertColumn(1, L"Phrase", LVCFMT_LEFT, 300);
				m_history.InsertColumn(2, L"Mark", LVCFMT_CENTER, 45);
				m_history.InsertColumn(3, L"", LVCFMT_CENTER, 28);
				m_history.InsertColumn(4, L"Verdict", LVCFMT_LEFT, 200);

				SetDlgItemText(IDC_PR_TEXT, m_settings.practiceText.empty() ? practice::SampleText : Utf8ToWide(m_settings.practiceText).c_str());
				FillVoices();
				static const double speeds[] = { 0.7, 0.8, 0.9, 1.0, 1.1, 1.2, 1.3, 1.4 };
				int speedIndex = 3;
				for (int i = 0; i < int(sizeof(speeds) / sizeof(speeds[0])); ++i)
				{
					wchar_t text[16] = {};
					swprintf_s(text, L"%.1fx", speeds[i]);
					m_speedCombo.AddString(text);
					m_speeds.push_back(speeds[i]);
					if (std::fabs(speeds[i] - m_settings.practiceSpeed) < 0.01)
						speedIndex = i;
				}
				m_speedCombo.SetCurSel(speedIndex);
				CheckDlgButton(IDC_PR_PLAYBACK, m_settings.practicePlayBack ? BST_CHECKED : BST_UNCHECKED);
				CheckDlgButton(IDC_PR_RANDOM, m_settings.practiceRandomVoice ? BST_CHECKED : BST_UNCHECKED);

				CreateSession();
				m_ready = true;
				UpdateUi();
				SetTimer(TimerId, TimerMs);
				GotoDlgCtrl(GetDlgItem(IDC_PR_NEXT));
				return FALSE;   // focus set
			}

			void CreateFonts()
			{
				CFontHandle dialogFont = GetFont();
				LOGFONT font = {};
				dialogFont.GetLogFont(&font);
				LOGFONT big = font;
				big.lfHeight = font.lfHeight * 17 / 10;
				m_phraseFont.CreateFontIndirect(&big);
				big.lfHeight = font.lfHeight * 15 / 10;
				big.lfWeight = FW_BOLD;
				m_scoreFont.CreateFontIndirect(&big);
				GetDlgItem(IDC_PR_PHRASE).SetFont(m_phraseFont);
				GetDlgItem(IDC_PR_SCORE).SetFont(m_scoreFont);
			}

			void FillVoices()
			{
				std::string wanted = m_settings.practiceVoice.empty() ? std::string("af_heart") : m_settings.practiceVoice;
				int selected = 0;
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
				for (const core::tts::SVoice& voice : core::tts::GetKokoroVoices())
				{
					const int index = m_voiceCombo.AddString(Utf8ToWide(voice.name).c_str());
					m_voiceIds.push_back(voice.id);
					if (voice.id == wanted)
						selected = index;
				}
#endif
				if (m_voiceIds.empty())
				{
					m_voiceCombo.AddString(L"(no TTS in this build)");
					m_voiceIds.push_back(std::string());
				}
				m_voiceCombo.SetCurSel(selected);
			}

			// The session: the saved microphone and speaker, the source text's sentences, the
			// phoneme engine (shared recognizer) and Kokoro (shared synthesizers).
			void CreateSession()
			{
				try
				{
					core::session::SSessionDependencies deps;
					const core::audio::IAudioDeviceDescriptorPtr microphone = FindDevice(core::audio::EAudioDirection::Capture, m_settings.microphoneId);
					const core::audio::IAudioDeviceDescriptorPtr speaker = FindDevice(core::audio::EAudioDirection::Playback, m_settings.speakerId);
					if (!microphone)
						throw std::runtime_error("No microphone found (Tools > Settings).");
					if (!speaker)
						throw std::runtime_error("No speaker found (Tools > Settings).");
					m_recorderFactory = core::audio::CreateRecorderFactory(m_deviceFactory);
					m_playerFactory = core::audio::CreateAudioPlayerFactory(m_deviceFactory);
					deps.recorder = m_recorderFactory->CreateRecorder(microphone);
					deps.player = m_playerFactory->CreatePlayer(speaker);
					deps.phraseSource = core::llm::CreateSourceTextPhraseSource();

					core::scoring::SPronunciationEngineConfig engine;
					engine.phonemizerFactory = core::phonetics::CreateEspeakPhonemizerFactory();
					engine.recognizer.modelPath = m_asrModelPath;
					bool canScore = false;
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
					engine.recognizerFactory = std::make_shared<practice::CSharedRecognizerFactory>(
						core::asr::CreateOnnxPhonemeRecognizerFactory(), m_recognition ? m_recognition->GetRecognizer() : nullptr);
					canScore = !m_asrModelPath.empty() || (m_recognition && m_recognition->GetRecognizer());

					core::tts::SKokoroConfig kokoro;
					kokoro.modelDir = m_tts ? m_tts->GetModelFolder() : std::string();
					m_synthesizers = std::make_shared<practice::CSharedSynthesizerFactory>(
						core::tts::CreateKokoroSynthesizerFactory(kokoro),
						m_tts ? m_tts->GetSynthesizer(false) : nullptr, m_tts ? m_tts->GetSynthesizer(true) : nullptr);
					deps.synthesizerFactory = m_synthesizers;
#endif
					deps.engineFactory = core::scoring::CreatePronunciationEngineFactory(engine);
					if (!canScore)
						m_notice = L"No speech recognition model (Tools > Settings or Models > Download models): takes are not scored.";

					core::session::SSessionConfig config = ReadConfig();
					config.engine = canScore ? core::scoring::EEngineType::Phoneme : core::scoring::EEngineType::None;
					m_session = core::session::CreateTrainingSession(deps, config);
					m_session->SetListener(this);
				}
				catch (const std::exception& exc)
				{
					m_session.reset();
					m_notice = L"Cannot start the practice: " + Utf8ToWide(exc.what());
				}
			}

			core::audio::IAudioDeviceDescriptorPtr FindDevice(core::audio::EAudioDirection direction, const std::string& id)
			{
				core::audio::IAudioDeviceDescriptorPtr device;
				if (!id.empty())
					device = m_deviceFactory->FindDevice(direction, id);
				return device ? device : m_deviceFactory->GetDefaultDevice(direction);
			}

			LRESULT OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& bHandled)
			{
				KillTimer(TimerId);
				SaveSettings();
				m_session.reset();   // stops the devices, joins the session's threads
				bHandled = FALSE;
				return 0;
			}

			// ---- options -----------------------------------------------------------------------

			std::string SelectedVoice()
			{
				const int index = m_voiceCombo.GetCurSel();
				return index >= 0 && size_t(index) < m_voiceIds.size() ? m_voiceIds[size_t(index)] : std::string();
			}

			double SelectedSpeed()
			{
				const int index = m_speedCombo.GetCurSel();
				return index >= 0 && size_t(index) < m_speeds.size() ? m_speeds[size_t(index)] : 1.0;
			}

			core::session::SSessionConfig ReadConfig()
			{
				core::session::SSessionConfig config = m_session ? m_session->GetConfig() : core::session::SSessionConfig();
				const std::string voice = SelectedVoice();
				config.language = CTtsController::IsBritishVoice(voice) ? m_british : m_american;
				config.voice = voice;
				config.sourceText = WideToUtf8(GetText(IDC_PR_TEXT));
				config.promptSpeed = SelectedSpeed();
				config.playBackTake = IsDlgButtonChecked(IDC_PR_PLAYBACK) == BST_CHECKED;
				config.randomVoice = IsDlgButtonChecked(IDC_PR_RANDOM) == BST_CHECKED;
				config.historyLimit = 50;
				return config;
			}

			LRESULT OnOptionChanged(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (!m_ready || !m_session)
					return 0;
				if (!m_session->Configure(ReadConfig()) && wID == IDC_PR_VOICE)
					m_notice = L"Finish the take first: the accent changes after it.";
				UpdateUi();
				return 0;
			}

			void SaveSettings()
			{
				m_settings.practiceText = WideToUtf8(GetText(IDC_PR_TEXT));
				if (m_settings.practiceText == WideToUtf8(practice::SampleText))
					m_settings.practiceText.clear();
				m_settings.practiceVoice = SelectedVoice();
				m_settings.practiceSpeed = SelectedSpeed();
				m_settings.practicePlayBack = IsDlgButtonChecked(IDC_PR_PLAYBACK) == BST_CHECKED;
				m_settings.practiceRandomVoice = IsDlgButtonChecked(IDC_PR_RANDOM) == BST_CHECKED;
			}

			// ---- commands ----------------------------------------------------------------------

			LRESULT OnNext(WORD, WORD, HWND, BOOL&)
			{
				if (m_session)
					m_session->NextPhrase();
				FocusRecord();
				return 0;
			}

			// A clicked push button would take Enter for itself: Enter stays "record / stop".
			void FocusRecord()
			{
				CWindow record = GetDlgItem(IDC_PR_RECORD);
				if (record.IsWindowEnabled())
					GotoDlgCtrl(record);
				else
					SetFocus();
			}

			LRESULT OnListen(WORD, WORD, HWND, BOOL&)
			{
				if (m_session)
					m_session->PlayPrompt(false);
				FocusRecord();
				return 0;
			}

			LRESULT OnListenSlowly(WORD, WORD, HWND, BOOL&)
			{
				if (m_session)
					m_session->PlayPrompt(true);
				FocusRecord();
				return 0;
			}

			// Record, or stop the recording (Enter).
			LRESULT OnRecord(WORD, WORD, HWND, BOOL&)
			{
				if (!m_session)
					return 0;
				if (m_session->GetStatus().state == EState::Recording)
					m_session->StopAttempt();
				else
					m_session->StartAttempt();
				return 0;
			}

			LRESULT OnMyTake(WORD, WORD, HWND, BOOL&)
			{
				if (m_session)
					m_session->PlayTake();
				FocusRecord();
				return 0;
			}

			LRESULT OnSelfTest(WORD, WORD, HWND, BOOL&)
			{
				if (m_session)
					m_session->TestWithReference();
				FocusRecord();
				return 0;
			}

			LRESULT OnStop(WORD, WORD, HWND, BOOL&)
			{
				StopRunning();
				FocusRecord();
				return 0;
			}

			// A playback is stopped (a take played before scoring is still scored); anything
			// else is cancelled.
			bool StopRunning()
			{
				if (!m_session)
					return false;
				if (m_session->GetStatus().state == EState::Playing && m_session->StopPlayback())
					return true;
				return m_session->Cancel();
			}

			LRESULT OnSayWord(WORD, WORD, HWND, BOOL&)
			{
				const int index = m_wordCombo.GetCurSel();
				if (m_session && index >= 0 && size_t(index) < m_words.size())
					m_session->SpeakWord(m_words[size_t(index)], true);
				FocusRecord();
				return 0;
			}

			LRESULT OnExample(WORD, WORD wID, HWND, BOOL&)
			{
				const size_t index = size_t(wID - IDC_PR_EXAMPLE1);
				if (m_session && index < m_examples.size() && !m_examples[index].empty())
					m_session->SpeakWord(m_examples[index], false);   // an example word: normal speed
				FocusRecord();
				return 0;
			}

			LRESULT OnRetry(WORD, WORD, HWND, BOOL&)
			{
				if (m_session)
					m_session->Reload();
				return 0;
			}

			LRESULT OnClose(WORD, WORD, HWND, BOOL&)
			{
				EndDialog(IDCANCEL);
				return 0;
			}

			// Esc: stop what runs; close when nothing does.
			LRESULT OnEscape(WORD, WORD, HWND, BOOL&)
			{
				if (!StopRunning())
					EndDialog(IDCANCEL);
				return 0;
			}

			LRESULT OnHistoryDoubleClick(int, LPNMHDR header, BOOL&)
			{
				const NMITEMACTIVATE* item = reinterpret_cast<const NMITEMACTIVATE*>(header);
				if (m_session && item->iItem >= 0 && size_t(item->iItem) < m_rows.size() && m_rows[size_t(item->iItem)])
					m_session->PlayTake(m_rows[size_t(item->iItem)]);
				return 0;
			}

			// ---- session -> UI -----------------------------------------------------------------

			// On a session thread: one message at a time is enough, the handler reads the newest state.
			void OnSessionChanged() override
			{
				if (!m_messagePending.exchange(true))
					::PostMessage(m_hWnd, WM_SESSION_CHANGED, 0, 0);
			}

			LRESULT OnSessionChangedMessage(UINT, WPARAM, LPARAM, BOOL&)
			{
				m_messagePending = false;
				UpdateUi();
				return 0;
			}

			LRESULT OnTimer(UINT, WPARAM wParam, LPARAM, BOOL& bHandled)
			{
				if (wParam != TimerId)
				{
					bHandled = FALSE;
					return 0;
				}
				UpdateUi();
				return 0;
			}

			// The verdict line coloured like the reference's (good / warning / bad).
			LRESULT OnCtlColorStatic(UINT, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
			{
				if (reinterpret_cast<HWND>(lParam) != GetDlgItem(IDC_PR_SCORE).m_hWnd)
				{
					bHandled = FALSE;
					return 0;
				}
				CDCHandle dc(reinterpret_cast<HDC>(wParam));
				COLORREF color = ::GetSysColor(COLOR_WINDOWTEXT);
				switch (m_scoreTone)
				{
				case core::session::EVerdictTone::Good: color = RGB(0x1B, 0x8A, 0x3A); break;
				case core::session::EVerdictTone::Warning: color = RGB(0xC0, 0x7A, 0x00); break;
				case core::session::EVerdictTone::Bad: color = RGB(0xC6, 0x28, 0x28); break;
				case core::session::EVerdictTone::Neutral: break;
				}
				dc.SetTextColor(color);
				dc.SetBkMode(TRANSPARENT);
				return reinterpret_cast<LRESULT>(::GetSysColorBrush(COLOR_BTNFACE));
			}

			void UpdateUi()
			{
				if (!m_ready)
					return;
				if (!m_session)
				{
					SetText(IDC_PR_STATE, L"");
					SetText(IDC_PR_MESSAGE, m_notice);
					for (int id : { IDC_PR_NEXT, IDC_PR_LISTEN, IDC_PR_SLOW, IDC_PR_RECORD, IDC_PR_MYTAKE, IDC_PR_SELFTEST,
						IDC_PR_STOP, IDC_PR_SAYWORD, IDC_PR_EXAMPLE1, IDC_PR_EXAMPLE2, IDC_PR_EXAMPLE3, IDC_PR_RETRY })
						GetDlgItem(id).EnableWindow(FALSE);
					return;
				}
				const core::session::SSessionStatus s = m_session->GetStatus();

				SetText(IDC_PR_STATE, StateText(s));
				UpdateMeter(s);

				// the phrase
				if (s.phraseId != m_phraseId)
				{
					m_phraseId = s.phraseId;
					FillWords(s.phrase);
				}
				SetText(IDC_PR_PHRASE, s.phrase.empty() ? std::wstring(L"Press \"Next phrase\" to start.") : Utf8ToWide(s.phrase));
				SetText(IDC_PR_TRANSLATION, s.phrase.empty() ? std::wstring() : VoiceText(s));

				// the result
				if (s.lastAttempt != m_shownAttempt || s.lastIsSelfTest != m_shownSelfTest)
				{
					m_shownAttempt = s.lastAttempt;
					m_shownSelfTest = s.lastIsSelfTest;
					ShowResult(s.lastAttempt, s.lastIsSelfTest);
				}
				SetText(IDC_PR_STATS, StatsText(s));
				if (s.historyRevision != m_historyRevision)
				{
					m_historyRevision = s.historyRevision;
					FillHistory();
				}

				if (s.messageId != m_messageId)
				{
					m_messageId = s.messageId;
					m_notice = Utf8ToWide(s.message);
				}
				if (m_synthesizers && s.state != EState::Loading && s.state != EState::Error)
				{
					const std::string ttsError = m_synthesizers->GetError();
					if (ttsError != m_ttsError)
					{
						m_ttsError = ttsError;
						if (!ttsError.empty())
							m_notice = L"No spoken prompts: " + Utf8ToWide(ttsError) + L"  (Models > Download models: Kokoro)";
					}
				}
				SetText(IDC_PR_MESSAGE, s.state == EState::Error ? L"Error: " + Utf8ToWide(s.error) : m_notice);

				// the buttons
				const bool recording = s.state == EState::Recording;
				SetText(IDC_PR_RECORD, recording ? L"Stop  (Enter)" : L"Record  (Enter)");
				GetDlgItem(IDC_PR_NEXT).EnableWindow(s.canNextPhrase);
				GetDlgItem(IDC_PR_LISTEN).EnableWindow(s.canPlayPrompt);
				GetDlgItem(IDC_PR_SLOW).EnableWindow(s.canPlayPrompt);
				GetDlgItem(IDC_PR_RECORD).EnableWindow(s.canRecord || recording);
				GetDlgItem(IDC_PR_MYTAKE).EnableWindow(s.canPlayTake);
				GetDlgItem(IDC_PR_SELFTEST).EnableWindow(s.canSelfTest);
				GetDlgItem(IDC_PR_STOP).EnableWindow(s.canStop || s.state == EState::Preparing || s.state == EState::Analyzing);
				const bool free = s.state == EState::Ready || (s.state == EState::Playing && !s.analyzeAfterPlayback);
				GetDlgItem(IDC_PR_SAYWORD).EnableWindow(free && s.prompt && !m_words.empty());
				for (int i = 0; i < 3; ++i)
					GetDlgItem(IDC_PR_EXAMPLE1 + i).EnableWindow(free && s.prompt && size_t(i) < m_examples.size() && !m_examples[size_t(i)].empty());
				GetDlgItem(IDC_PR_RETRY).ShowWindow(s.state == EState::Error ? SW_SHOW : SW_HIDE);
				const bool settled = s.state == EState::Idle || s.state == EState::Ready || s.state == EState::Error
					|| (s.state == EState::Playing && !s.analyzeAfterPlayback);
				GetDlgItem(IDC_PR_VOICE).EnableWindow(settled);
			}

			std::wstring StateText(const core::session::SSessionStatus& s)
			{
				wchar_t line[200] = {};
				switch (s.state)
				{
				case EState::Loading:
					swprintf_s(line, L"Loading: %s (%.0f%%)", Utf8ToWide(s.progressStage).c_str(), s.progress * 100.0);
					return line;
				case EState::Idle:
					return L"Ready for the first phrase.";
				case EState::Preparing:
					return s.prepare == core::session::EPrepareStage::Phrase ? L"Getting the next phrase..." : L"Speaking the phrase (synthesizing)...";
				case EState::Ready:
					return s.lastAttempt ? L"Try again, or take the next phrase." : L"Your turn: press Record (Enter) and say the phrase.";
				case EState::Playing:
					switch (s.playback)
					{
					case EPlayback::Prompt: return L"Listen...";
					case EPlayback::Word: return L"Playing the word...";
					case EPlayback::Take: return s.analyzeAfterPlayback ? L"Your take (scored next)... Esc skips" : L"Your take...";
					case EPlayback::SelfTest: return L"Self-test: the prompt, then scored as your take...";
					case EPlayback::None: break;
					}
					return L"Playing...";
				case EState::Recording:
					swprintf_s(line, L"Recording %.1f s%s - stops after %u s of silence, or press Enter.",
						s.recordingSeconds, s.speechHeard ? L", speech heard" : L"",
						unsigned(m_session->GetConfig().recorder.silenceTimeoutMs / 1000));
					return line;
				case EState::Analyzing:
					return L"Scoring...";
				case EState::Error:
					return L"The models could not be loaded.";
				}
				return std::wstring();
			}

			void UpdateMeter(const core::session::SSessionStatus& s)
			{
				int position = 0;
				if (s.state == EState::Loading)
					position = int(s.progress * MeterRange);
				else if (s.state == EState::Recording)
				{
					// peak in dB: -60 .. 0 dB
					const double db = s.inputLevel.peak > 0.0f ? 20.0 * std::log10(s.inputLevel.peak) : -100.0;
					position = int((std::min)(1.0, (std::max)(0.0, (db + 60.0) / 60.0)) * MeterRange);
				}
				else if (s.state == EState::Playing && s.playbackDuration > 0.0)
					position = int((std::min)(1.0, s.playbackPosition / s.playbackDuration) * MeterRange);
				m_meter.SetPos(position);
			}

			std::wstring VoiceText(const core::session::SSessionStatus& s)
			{
				std::wstring text;
				if (!s.translation.empty())
					text = Utf8ToWide(s.translation) + L"    ";
				if (!s.voice.empty())
				{
					std::wstring name = Utf8ToWide(s.voice);
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
					for (const core::tts::SVoice& voice : core::tts::GetKokoroVoices())
					{
						if (voice.id == s.voice)
							name = Utf8ToWide(voice.name);
					}
#endif
					text += L"Voice: " + name;
				}
				return text;
			}

			// The words of the phrase for "Say a word" (punctuation trimmed).
			void FillWords(const std::string& phrase)
			{
				m_wordCombo.ResetContent();
				m_words.clear();
				std::wstring wide = Utf8ToWide(phrase);
				size_t pos = 0;
				while (pos < wide.size())
				{
					while (pos < wide.size() && iswspace(wide[pos]))
						++pos;
					size_t end = pos;
					while (end < wide.size() && !iswspace(wide[end]))
						++end;
					std::wstring word = wide.substr(pos, end - pos);
					while (!word.empty() && iswpunct(word.back()))
						word.pop_back();
					while (!word.empty() && iswpunct(word.front()))
						word.erase(word.begin());
					if (!word.empty())
					{
						m_wordCombo.AddString(word.c_str());
						m_words.push_back(WideToUtf8(word));
					}
					pos = end;
				}
				if (!m_words.empty())
					m_wordCombo.SetCurSel(0);
			}

			void ShowResult(const core::session::SAttemptPtr& attempt, bool selfTest)
			{
				m_examples.clear();
				m_scoreTone = core::session::EVerdictTone::Neutral;
				if (!attempt)
				{
					SetText(IDC_PR_SCORE, L"");
					SetText(IDC_PR_WORDS, L"");
					SetText(IDC_PR_WORKON, L"");
					for (int i = 0; i < 3; ++i)
						SetDlgItemText(IDC_PR_EXAMPLE1 + i, L"-");
					GetDlgItem(IDC_PR_SCORE).Invalidate();
					return;
				}
				const core::session::STakeMark& mark = attempt->mark;
				const core::scoring::SPronunciationResult& r = attempt->result;
				std::wstring score;
				if (!mark.scored)
					score = L"--   Scoring off: compare the takes by ear";
				else
				{
					wchar_t line[200] = {};
					swprintf_s(line, L"%s   %s   %s   (score %.1f%s)", Utf8ToWide(mark.text).c_str(),
						Utf8ToWide(core::session::ToString(mark.quality)).c_str(), r.passed ? L"- passed" : L"- try again",
						r.score, r.ceilingAnchor ? L", TTS anchor" : L"");
					score = line;
					m_scoreTone = core::session::ToneOf(mark.quality);
				}
				if (selfTest)
					score += L"   [self-test]";
				SetText(IDC_PR_SCORE, score);
				GetDlgItem(IDC_PR_SCORE).Invalidate();

				std::wstring words;
				for (const core::scoring::SWordScore& word : r.words)
				{
					if (word.expected.empty())
						continue;
					const wchar_t* sign = word.level == core::scoring::EWordLevel::Good ? L"✓"
						: word.level == core::scoring::EWordLevel::Ok ? L"~" : L"✗";
					words += Utf8ToWide(word.word) + L" " + sign + L"   ";
				}
				SetText(IDC_PR_WORDS, words.empty() ? std::wstring() : L"Words:  " + words);

				SetText(IDC_PR_WORKON, r.weakPhones.empty() ? std::wstring() : std::wstring(L"Work on:"));
				for (int i = 0; i < 3; ++i)
				{
					std::wstring caption = L"-";
					std::string example;
					if (size_t(i) < r.weakPhones.size())
					{
						const core::scoring::SWeakPhone& weak = r.weakPhones[size_t(i)];
						caption = L"/" + Utf8ToWide(weak.phone) + L"/";
						if (!weak.exampleWord.empty())
							caption += L"  " + Utf8ToWide(weak.exampleWord) + L" ▶";
						example = weak.exampleWord;
					}
					SetDlgItemText(IDC_PR_EXAMPLE1 + i, caption.c_str());
					m_examples.push_back(example);
				}
			}

			std::wstring StatsText(const core::session::SSessionStatus& s)
			{
				const core::session::SSessionStats& stats = s.stats;
				if (stats.phrases == 0)
					return s.scoring ? L"No scored takes yet." : L"Scoring is off.";
				wchar_t line[300] = {};
				const bool graded = stats.maximum == 5.0;
				swprintf_s(line, graded ? L"Phrases %u   average %.2f / 5   passed %u of %u takes   this phrase:"
					: L"Phrases %u   average %.0f / 100   passed %u of %u takes   this phrase:",
					stats.phrases, stats.average, stats.passed, stats.takes);
				std::wstring text = line;
				for (double value : stats.currentAttempts)
				{
					swprintf_s(line, graded ? L" %.2f" : L" %.0f", value);
					text += line;
				}
				return text;
			}

			void FillHistory()
			{
				const std::vector<core::session::SHistoryEntry> history = m_session->GetHistory();
				m_history.SetRedraw(FALSE);
				m_history.DeleteAllItems();
				m_rows.clear();
				// newest first
				int row = 0;
				for (auto it = history.rbegin(); it != history.rend(); ++it, ++row)
				{
					const core::session::SHistoryEntry& entry = *it;
					const std::wstring number = entry.attempt && entry.attempt->id ? std::to_wstring(entry.attempt->id) : std::wstring();
					m_history.InsertItem(row, number.c_str());
					m_history.SetItemText(row, 1, Utf8ToWide(entry.phrase).c_str());
					std::wstring mark;
					std::wstring trend;
					std::wstring verdict;
					switch (entry.kind)
					{
					case core::session::SHistoryEntry::EKind::Attempt:
						mark = Utf8ToWide(entry.attempt->mark.text);
						trend = entry.trend == core::session::ETrend::Up ? L"▲" : entry.trend == core::session::ETrend::Down ? L"▼"
							: entry.trend == core::session::ETrend::Same ? L"=" : L"";
						verdict = Utf8ToWide(core::session::ToString(entry.attempt->mark.quality));
						if (!entry.attempt->result.weakPhones.empty())
						{
							verdict += L"  - work on";
							for (const core::scoring::SWeakPhone& weak : entry.attempt->result.weakPhones)
								verdict += L" /" + Utf8ToWide(weak.phone) + L"/";
						}
						break;
					case core::session::SHistoryEntry::EKind::Unscored:
						mark = L"--";
						verdict = L"Recorded (scoring off)";
						break;
					case core::session::SHistoryEntry::EKind::Error:
						verdict = Utf8ToWide(entry.text);
						break;
					}
					m_history.SetItemText(row, 2, mark.c_str());
					m_history.SetItemText(row, 3, trend.c_str());
					m_history.SetItemText(row, 4, verdict.c_str());
					m_rows.push_back(entry.attempt);
				}
				m_history.SetRedraw(TRUE);
			}

			// ---- helpers ---------------------------------------------------------------------

			std::wstring GetText(int id)
			{
				CWindow window = GetDlgItem(id);
				std::wstring text(size_t(window.GetWindowTextLength()) + 1, L'\0');
				text.resize(size_t(window.GetWindowText(&text[0], int(text.size()))));
				return text;
			}

			// Sets a control's text only when it changed (no flicker at 20 Hz updates).
			void SetText(int id, const std::wstring& text)
			{
				const auto found = m_shownText.find(id);
				if (found != m_shownText.end() && found->second == text)
					return;
				m_shownText[id] = text;
				SetDlgItemText(id, text.c_str());
			}

		private:
			core::audio::IAudioDeviceFactoryPtr m_deviceFactory;
			CRecognitionController* m_recognition = nullptr;
			CTtsController* m_tts = nullptr;
			std::string m_asrModelPath;
			SAudioSettings m_settings;
			core::common::SLanguageProfilePtr m_american;
			core::common::SLanguageProfilePtr m_british;

			std::shared_ptr<practice::CSharedSynthesizerFactory> m_synthesizers;
			core::audio::IRecorderFactoryPtr m_recorderFactory;
			core::audio::IAudioPlayerFactoryPtr m_playerFactory;
			core::session::ITrainingSessionPtr m_session;
			std::atomic<bool> m_messagePending{ false };
			bool m_ready = false;

			CFont m_phraseFont;
			CFont m_scoreFont;
			CProgressBarCtrl m_meter;
			CComboBox m_voiceCombo;
			CComboBox m_speedCombo;
			CComboBox m_wordCombo;
			CListViewCtrl m_history;
			std::vector<std::string> m_voiceIds;
			std::vector<double> m_speeds;
			std::vector<std::string> m_words;
			std::vector<std::string> m_examples;
			std::vector<core::session::SAttemptPtr> m_rows;   // parallel to the history rows

			uint64_t m_phraseId = ~uint64_t(0);
			core::session::SAttemptPtr m_shownAttempt;
			bool m_shownSelfTest = false;
			uint64_t m_historyRevision = ~uint64_t(0);
			uint64_t m_messageId = 0;
			std::wstring m_notice;
			std::string m_ttsError;
			core::session::EVerdictTone m_scoreTone = core::session::EVerdictTone::Neutral;
			std::map<int, std::wstring> m_shownText;
		};
	}
}
