#pragma once

#include "resource.h"
#include "AudioSettings.h"
#include "AudioSettingsDlg.h"
#include "ModelsDlg.h"
#include "PracticeDlg.h"

#include "Core/Phonetics/EspeakPhonemizer.h"

#include "Core/Audio/Windows/WasapiDeviceFactory.h"
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
#include "Core/Asr/OnnxPhonemeRecognizerFactory.h"
#include "Core/Tts/KokoroSynthesizer.h"
#endif

namespace LanguageTrainer
{
	namespace testapp
	{
		// Main window of the test app: menu (File, Tools > Settings...), the chosen
		// devices drawn in the client area, a status bar. More test pages come later.
		class CMainFrame : public CFrameWindowImpl<CMainFrame>, public CMessageFilter
		{
		public:
			DECLARE_FRAME_WND_CLASS(L"LanguageTrainerTestAppWTL", IDR_MAINFRAME)

			BOOL PreTranslateMessage(MSG* pMsg) override
			{
				return CFrameWindowImpl<CMainFrame>::PreTranslateMessage(pMsg);
			}

			BEGIN_MSG_MAP(CMainFrame)
				MESSAGE_HANDLER(WM_CREATE, OnCreate)
				MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
				MESSAGE_HANDLER(WM_PAINT, OnPaint)
				COMMAND_ID_HANDLER(ID_APP_EXIT, OnFileExit)
				COMMAND_ID_HANDLER(ID_TOOLS_SETTINGS, OnSettings)
				COMMAND_ID_HANDLER(ID_MODELS_DOWNLOAD, OnModels)
				COMMAND_ID_HANDLER(ID_PRACTICE_START, OnPractice)
				CHAIN_MSG_MAP(CFrameWindowImpl<CMainFrame>)
			END_MSG_MAP()

		private:
			LRESULT OnCreate(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/)
			{
				CreateSimpleStatusBar(L"Ready");

				CMessageLoop* loop = _Module.GetMessageLoop();
				if (loop != nullptr)
					loop->AddMessageFilter(this);

				m_settings.Load();
				m_modelSettings.Load();
				try
				{
					m_deviceFactory = core::audio::windows::CreateWasapiDeviceFactory();
				}
				catch (std::exception& exc)
				{
					MessageBox(Utf8ToWide(exc.what()).c_str(), L"Audio", MB_OK | MB_ICONERROR);
				}
				UpdateDeviceText();

				// Lives as long as the window, so the model loads once, not per dialog.
				core::asr::IPhonemeRecognizerFactoryPtr recognizerFactory;
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
				recognizerFactory = core::asr::CreateOnnxPhonemeRecognizerFactory();
#endif
				m_recognition.reset(new CRecognitionController(recognizerFactory));

				// Kokoro text-to-speech (models\kokoro, tools\download_kokoro.bat), loaded when the
				// settings dialog first opens.
				CTtsController::TFactoryMaker makeKokoro;
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
				makeKokoro = [](const std::string& modelDir)
				{
					core::tts::SKokoroConfig config;
					config.modelDir = modelDir;
					return core::tts::CreateKokoroSynthesizerFactory(config);
				};
#endif
				m_tts.reset(new CTtsController(makeKokoro));
				m_tts->SetModelFolder(KokoroFolder());

				// espeak-ng.dll and espeak-ng-data next to the exe (copied by the build).
				try
				{
					const core::phonetics::IPhonemizerFactoryPtr espeak = core::phonetics::CreateEspeakPhonemizerFactory();
					m_phonemizer = espeak->CreatePhonemizer("en-us");
					m_phonemizerGb = espeak->CreatePhonemizer("en-gb");
				}
				catch (const std::exception& exc)
				{
					m_phonemizerError = exc.what();
				}
				return 0;
			}

			LRESULT OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& bHandled)
			{
				CMessageLoop* loop = _Module.GetMessageLoop();
				if (loop != nullptr)
					loop->RemoveMessageFilter(this);
				PostQuitMessage(0);
				bHandled = FALSE;
				return 0;
			}

			LRESULT OnPaint(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/)
			{
				CPaintDC dc(m_hWnd);

				RECT rc = {};
				GetClientRect(&rc);
				if (m_hWndStatusBar != nullptr)
				{
					RECT status = {};
					::GetWindowRect(m_hWndStatusBar, &status);
					rc.bottom -= status.bottom - status.top;
				}
				::InflateRect(&rc, -16, -16);

				dc.SetBkMode(TRANSPARENT);
				HFONT oldFont = dc.SelectFont(AtlGetDefaultGuiFont());
				dc.DrawText(m_deviceText.c_str(), -1, &rc, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
				dc.SelectFont(oldFont);
				return 0;
			}

			LRESULT OnFileExit(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				PostMessage(WM_CLOSE);
				return 0;
			}

			LRESULT OnSettings(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (!m_deviceFactory)
					return 0;

				CAudioSettingsDlg dlg(m_deviceFactory, m_recognition.get(), m_tts.get(), m_phonemizer, m_phonemizerGb, m_phonemizerError, m_settings);
				if (dlg.DoModal(m_hWnd) == IDOK)
				{
					m_settings = dlg.GetSettings();
					UpdateDeviceText();
				}
				else
				{
					m_settings.asrModelPath = dlg.GetSettings().asrModelPath;   // a loaded model stays loaded
					m_settings.asrPhrase = dlg.GetSettings().asrPhrase;
					m_settings.ttsVoice = dlg.GetSettings().ttsVoice;
				}
				m_settings.Save();
				return 0;
			}

			LRESULT OnPractice(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (!m_deviceFactory)
					return 0;
				CPracticeDlg dlg(m_deviceFactory, m_recognition.get(), m_tts.get(), AsrModelFolder(), m_settings);
				dlg.DoModal(m_hWnd);
				const SAudioSettings& practice = dlg.GetSettings();
				m_settings.practiceText = practice.practiceText;
				m_settings.practiceVoice = practice.practiceVoice;
				m_settings.practiceSpeed = practice.practiceSpeed;
				m_settings.practicePlayBack = practice.practicePlayBack;
				m_settings.practiceRandomVoice = practice.practiceRandomVoice;
				m_settings.Save();
				return 0;
			}

			// The recognizer's folder: the one chosen in Settings, else the installed
			// "wav2vec2-phoneme" of the models folder; empty when there is none.
			std::string AsrModelFolder() const
			{
				if (!m_settings.asrModelPath.empty())
					return m_settings.asrModelPath;
				const std::string root = m_modelSettings.root.empty() ? CModelsDlg::DefaultRoot() : m_modelSettings.root;
				const std::string installed = root + "\\wav2vec2-phoneme";
				const std::wstring model = Utf8ToWide(installed) + L"\\model.onnx";
				if (::GetFileAttributesW(model.c_str()) != INVALID_FILE_ATTRIBUTES)
					return installed;
				return std::string();
			}

			LRESULT OnModels(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				CModelsDlg dlg(m_modelSettings);
				dlg.DoModal(m_hWnd);
				m_modelSettings = dlg.GetSettings();
				m_modelSettings.Save();

				// A freshly installed phoneme recognizer becomes the one the app uses.
				const std::string& asrPath = dlg.GetInstalledAsrPath();
				if (!asrPath.empty())
				{
					m_settings.asrModelPath = asrPath;
					m_settings.Save();
					if (m_recognition)
						m_recognition->LoadModel(asrPath);
					::SetWindowText(m_hWndStatusBar, (L"Speech recognition model: " + Utf8ToWide(asrPath)).c_str());
				}
				// Likewise Kokoro: the next settings dialog speaks with it.
				if (m_tts)
				{
					const std::string folder = dlg.GetInstalledTtsPath().empty() ? KokoroFolder() : dlg.GetInstalledTtsPath();
					if (folder != m_tts->GetModelFolder())
					{
						m_tts->SetModelFolder(folder);
						m_tts->Load(folder);
					}
				}
				return 0;
			}

			// Kokoro's folder: "kokoro-en" in the models folder when Models > Download models
			// installed it, else models\kokoro of tools\download_kokoro.bat.
			std::string KokoroFolder() const
			{
				const std::string root = m_modelSettings.root.empty() ? CModelsDlg::DefaultRoot() : m_modelSettings.root;
				const std::string installed = root + "\\" + CModelsDlg::TtsModelId();
				const std::wstring model = Utf8ToWide(installed) + L"\\onnx\\model.onnx";
				if (::GetFileAttributesW(model.c_str()) != INVALID_FILE_ATTRIBUTES)
					return installed;
				return std::string(LANGUAGETRAINER_SOURCE_DIR) + "/models/kokoro";
			}

			// "Microphone: X / Speaker: Y", resolving saved ids and the defaults.
			void UpdateDeviceText()
			{
				std::wstring microphone = L"(no audio backend)";
				std::wstring speaker = microphone;
				if (m_deviceFactory)
				{
					try
					{
						microphone = DescribeDevice(core::audio::EAudioDirection::Capture, m_settings.microphoneId);
						speaker = DescribeDevice(core::audio::EAudioDirection::Playback, m_settings.speakerId);
					}
					catch (std::exception& exc)
					{
						microphone = speaker = L"error: " + Utf8ToWide(exc.what());
					}
				}

				m_deviceText = L"LanguageTrainer audio test\n\nMicrophone:  " + microphone + L"\nSpeaker:       " + speaker
					+ L"\n\nTools > Settings... (Ctrl+,) opens the audio device settings and tests."
					+ L"\nModels > Download models... installs the speech recognition model."
					+ L"\nPractice > Practice... (Ctrl+P) runs the practice loop.";
				if (m_hWndStatusBar != nullptr)
					::SetWindowText(m_hWndStatusBar, (L"Microphone: " + microphone + L"   |   Speaker: " + speaker).c_str());
				Invalidate();
			}

			std::wstring DescribeDevice(core::audio::EAudioDirection direction, const std::string& id)
			{
				if (!id.empty())
				{
					core::audio::IAudioDeviceDescriptorPtr device = m_deviceFactory->FindDevice(direction, id);
					if (device)
						return Utf8ToWide(device->GetName());
				}

				core::audio::IAudioDeviceDescriptorPtr device = m_deviceFactory->GetDefaultDevice(direction);
				std::wstring text = device ? L"Default - " + Utf8ToWide(device->GetName()) : L"none";
				if (!id.empty())
					text += L"  (saved device not found)";
				return text;
			}

		private:
			core::audio::IAudioDeviceFactoryPtr m_deviceFactory;
			SAudioSettings m_settings;
			SModelSettings m_modelSettings;
			core::phonetics::IPhonemizerPtr m_phonemizer;   // en-us; nullptr without espeak-ng
			core::phonetics::IPhonemizerPtr m_phonemizerGb; // en-gb (British voices)
			std::string m_phonemizerError;
			std::wstring m_deviceText;
			std::unique_ptr<CRecognitionController> m_recognition;   // joins its worker when destroyed
			std::unique_ptr<CTtsController> m_tts;                   // joins its worker when destroyed
		};
	}
}
