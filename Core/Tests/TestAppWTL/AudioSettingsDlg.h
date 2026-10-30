#pragma once

#include "resource.h"
#include "AudioSettings.h"
#include "AudioTestController.h"
#include "RecognitionController.h"
#include "TtsController.h"

#include "Core/Phonetics/IpaText.h"
#include "Core/Phonetics/Phonemizer.h"
#include "Core/Phonetics/PhoneInventory.h"
#include "Core/Scoring/PronunciationScorer.h"

#include <cmath>
#include <memory>

namespace LanguageTrainer
{
	namespace testapp
	{
		// Teams-like audio device page: speaker + test sound, microphone + live level,
		// test recording, and speech recognition of the recorded phrase. All audio work is
		// in CAudioTestController, recognition in CRecognitionController (owned by the main
		// window, so the model stays loaded); the dialog forwards clicks and polls both
		// from a 50 ms timer.
		class CAudioSettingsDlg : public CDialogImpl<CAudioSettingsDlg>
		{
		public:
			enum { IDD = IDD_AUDIO_SETTINGS };

			// american/british: the expected phones of the phrase (espeak en-us / en-gb), picked by
			// the accent of the selected TTS voice; nullptr when espeak-ng is missing
			// (phonemizerError says why).
			CAudioSettingsDlg(IAudioDeviceFactoryPtr deviceFactory, CRecognitionController* recognition, CTtsController* tts,
				core::phonetics::IPhonemizerPtr american, core::phonetics::IPhonemizerPtr british,
				const std::string& phonemizerError, const SAudioSettings& settings)
				: m_deviceFactory(std::move(deviceFactory))
				, m_recognition(recognition)
				, m_tts(tts)
				, m_settings(settings)
				, m_american(std::move(american))
				, m_british(std::move(british))
				, m_phonemizerError(phonemizerError)
			{
				// English calibration, "global" anchor (no TTS reference take here).
				m_scorer = core::scoring::CreatePronunciationScorerFactory()->CreateScorer(
					core::scoring::EnglishCalibration(), core::phonetics::CreatePanphonInventory());
			}

			const SAudioSettings& GetSettings() const { return m_settings; }

			BEGIN_MSG_MAP(CAudioSettingsDlg)
				MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
				MESSAGE_HANDLER(WM_TIMER, OnTimer)
				MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
				COMMAND_HANDLER(IDC_SPEAKER_COMBO, CBN_SELCHANGE, OnSpeakerChanged)
				COMMAND_HANDLER(IDC_MIC_COMBO, CBN_SELCHANGE, OnMicrophoneChanged)
				COMMAND_HANDLER(IDC_SPEAKER_COMBO, CBN_DROPDOWN, OnSpeakerDropDown)
				COMMAND_HANDLER(IDC_MIC_COMBO, CBN_DROPDOWN, OnMicrophoneDropDown)
				COMMAND_ID_HANDLER(IDC_PLAY_TEST_SOUND, OnPlayTestSound)
				COMMAND_ID_HANDLER(IDC_TEST_RECORDING, OnTestRecording)
				COMMAND_ID_HANDLER(IDC_RECORD_PHRASE, OnRecordPhrase)
				COMMAND_ID_HANDLER(IDC_ASR_BROWSE, OnAsrBrowse)
				COMMAND_ID_HANDLER(IDC_ASR_LOAD, OnAsrLoad)
				COMMAND_ID_HANDLER(IDC_ASR_RECOGNIZE, OnAsrRecognize)
				COMMAND_HANDLER(IDC_ASR_PHRASE, EN_CHANGE, OnPhraseChanged)
				COMMAND_ID_HANDLER(IDC_TTS_SPEAK, OnTtsSpeak)
				COMMAND_HANDLER(IDC_TTS_VOICE, CBN_SELCHANGE, OnVoiceChanged)
				COMMAND_ID_HANDLER(IDOK, OnCloseCmd)
				COMMAND_ID_HANDLER(IDCANCEL, OnCloseCmd)
			END_MSG_MAP()

		private:
			enum
			{
				TimerId = 1,
				TimerMs = 50,
				TestRecordSeconds = 5
			};

			LRESULT OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/)
			{
				m_speakerCombo.Attach(GetDlgItem(IDC_SPEAKER_COMBO));
				m_micCombo.Attach(GetDlgItem(IDC_MIC_COMBO));
				m_levelBar.Attach(GetDlgItem(IDC_MIC_LEVEL));
				m_levelBar.SetRange(0, 100);

				try
				{
					m_controller.reset(new CAudioTestController(m_deviceFactory));
					FillCombo(m_speakerCombo, m_speakers, m_controller->GetSpeakers(), m_controller->GetDefaultSpeaker(), m_settings.speakerId);
					FillCombo(m_micCombo, m_microphones, m_controller->GetMicrophones(), m_controller->GetDefaultMicrophone(), m_settings.microphoneId);
				}
				catch (std::exception& exc)
				{
					ShowError(L"Cannot list the audio devices", exc);
				}

				ApplySpeaker();
				ApplyMicrophone();

				SetDlgItemText(IDC_ASR_MODEL_PATH, Utf8ToWide(m_settings.asrModelPath).c_str());
				SetDlgItemText(IDC_ASR_PHRASE, Utf8ToWide(m_settings.asrPhrase.empty() ? std::string("Hello, how are you today?") : m_settings.asrPhrase).c_str());
				UpdateExpected();
				if (m_recognition)
				{
					const CRecognitionController::SStatus asr = m_recognition->GetStatus();
					m_firstResultId = asr.resultId;   // results of earlier dialogs belong to their phrases
					// First time: load the saved model. After a failed load wait for the user.
					if (asr.state == CRecognitionController::EState::NoModel && asr.error.empty() && !m_settings.asrModelPath.empty())
						m_recognition->LoadModel(m_settings.asrModelPath);
				}
				UpdateRecognitionUi(CAudioTestController::SStatus());

				m_voiceCombo.Attach(GetDlgItem(IDC_TTS_VOICE));
				if (m_tts)
				{
					const CTtsController::SStatus tts = m_tts->GetStatus();
					m_ttsClipId = tts.clipId;   // clips of earlier dialogs are not played again
					m_ttsCeilingId = tts.ceilingReady ? tts.clipId : 0;
					if (tts.state == CTtsController::EState::NoModel && tts.error.empty() && m_tts->IsAvailable())
						m_tts->Load(m_tts->GetModelFolder());
				}

				SetTimer(TimerId, TimerMs);
				return TRUE;
			}

			LRESULT OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& bHandled)
			{
				KillTimer(TimerId);
				m_controller.reset();   // stops the microphone and the player
				bHandled = FALSE;
				return 0;
			}

			LRESULT OnTimer(UINT /*uMsg*/, WPARAM wParam, LPARAM /*lParam*/, BOOL& bHandled)
			{
				if (wParam != TimerId || !m_controller)
				{
					bHandled = FALSE;
					return 0;
				}

				CAudioTestController::SStatus status;
				try
				{
					status = m_controller->GetStatus();
				}
				catch (std::exception& exc)
				{
					m_controller->StopTest();
					ShowError(L"Test failed", exc);
				}

				// Peak in dB mapped to the bar: -60 dB .. 0 dB. Falls back slowly like a meter.
				const double db = status.level > 0.0f ? 20.0 * std::log10(status.level) : -100.0;
				const int target = (std::max)(0, (std::min)(100, int((db + 60.0) / 60.0 * 100.0)));
				m_levelShown = target >= m_levelShown ? target : (std::max)(target, m_levelShown - 4);
				m_levelBar.SetPos(m_levelShown);

				SetDlgItemText(IDC_MIC_STATUS, status.microphoneError.empty() ? L""
					: (L"Microphone stopped: " + Utf8ToWide(status.microphoneError)).c_str());

				UpdateTestUi(status);
				UpdateRecognitionUi(status);
				UpdateTtsUi(status);
				return 0;
			}

			LRESULT OnSpeakerChanged(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				ApplySpeaker();
				return 0;
			}

			LRESULT OnMicrophoneChanged(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				ApplyMicrophone();
				return 0;
			}

			// Devices come and go: refresh the list each time it opens, keeping the selection.
			LRESULT OnSpeakerDropDown(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				RefreshCombo(m_speakerCombo, m_speakers, true);
				return 0;
			}

			LRESULT OnMicrophoneDropDown(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				RefreshCombo(m_micCombo, m_microphones, false);
				return 0;
			}

			LRESULT OnPlayTestSound(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				try
				{
					if (m_controller)
						m_controller->PlayTestSound();
				}
				catch (std::exception& exc)
				{
					ShowError(L"Cannot play the test sound", exc);
				}
				return 0;
			}

			LRESULT OnRecordPhrase(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (!m_controller)
					return 0;

				try
				{
					if (m_lastState == CAudioTestController::EState::Idle)
					{
						m_lastTest = ELastTest::Phrase;
						m_controller->StartPhraseRecording();
					}
					else if (m_lastState == CAudioTestController::EState::RecordingPhrase)
						m_controller->StopPhraseRecording();   // ends the take; it is still played back
					else
						m_controller->StopTest();
				}
				catch (std::exception& exc)
				{
					ShowError(L"Cannot record a phrase", exc);
				}
				return 0;
			}

			LRESULT OnTestRecording(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (!m_controller)
					return 0;

				try
				{
					if (m_lastState == CAudioTestController::EState::Idle)
					{
						m_lastTest = ELastTest::FiveSeconds;
						m_controller->StartTestRecording(TestRecordSeconds);
					}
					else
						m_controller->StopTest();
				}
				catch (std::exception& exc)
				{
					ShowError(L"Cannot start the test recording", exc);
				}
				return 0;
			}

			LRESULT OnAsrBrowse(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				CFolderDialog dialog(m_hWnd, L"Choose the folder with model.onnx and vocab.json",
					BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON);
				const std::wstring current = GetModelPathText();
				if (!current.empty())
					dialog.SetInitialFolder(current.c_str());
				if (dialog.DoModal() == IDOK)
				{
					SetDlgItemText(IDC_ASR_MODEL_PATH, dialog.GetFolderPath());
					LoadModel();
				}
				return 0;
			}

			LRESULT OnAsrLoad(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				LoadModel();
				return 0;
			}

			LRESULT OnAsrRecognize(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (m_recognition && m_controller)
					m_recognition->Recognize(m_controller->GetLastPhrase(), m_recognizedPhraseId, WideToUtf8(GetWindowTextOf(IDC_ASR_PHRASE)));
				return 0;
			}

			LRESULT OnPhraseChanged(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				UpdateExpected();
				m_scoredResultId = 0;   // rescore the last take against the new phrase
				return 0;
			}

			// Another accent changes the expected phones (and the score of the last take).
			LRESULT OnVoiceChanged(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				UpdateExpected();
				m_scoredResultId = 0;
				return 0;
			}

			LRESULT OnTtsSpeak(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (m_tts)
					m_tts->Speak(WideToUtf8(GetWindowTextOf(IDC_ASR_PHRASE)), SelectedVoice(),
						m_recognition ? m_recognition->GetRecognizer() : nullptr);
				return 0;
			}

			LRESULT OnCloseCmd(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				m_settings.asrPhrase = WideToUtf8(GetWindowTextOf(IDC_ASR_PHRASE));
				if (!SelectedVoice().empty())
					m_settings.ttsVoice = SelectedVoice();
				if (wID == IDOK)
				{
					m_settings.speakerId = SelectedId(m_speakerCombo, m_speakers);
					m_settings.microphoneId = SelectedId(m_micCombo, m_microphones);
				}
				EndDialog(wID);
				return 0;
			}

		private:
			// Item 0 is "Default - <name>" (descriptor nullptr), then the devices.
			void FillCombo(CComboBox& combo, TAudioDeviceDescriptorList& items, const TAudioDeviceDescriptorList& devices,
				const IAudioDeviceDescriptorPtr& defaultDevice, const std::string& selectedId)
			{
				combo.ResetContent();
				items.clear();

				const std::wstring defaultName = defaultDevice ? L"Default - " + Utf8ToWide(defaultDevice->GetName()) : L"Default (none)";
				combo.AddString(defaultName.c_str());
				items.push_back(nullptr);

				int selection = 0;
				for (const IAudioDeviceDescriptorPtr& device : devices)
				{
					const int index = combo.AddString(Utf8ToWide(device->GetName()).c_str());
					items.push_back(device);
					if (!selectedId.empty() && device->GetId() == selectedId)
						selection = index;
				}
				combo.SetCurSel(selection);
			}

			void RefreshCombo(CComboBox& combo, TAudioDeviceDescriptorList& items, bool speakers)
			{
				if (!m_controller)
					return;
				try
				{
					const std::string selectedId = SelectedId(combo, items);
					if (speakers)
						FillCombo(combo, items, m_controller->GetSpeakers(), m_controller->GetDefaultSpeaker(), selectedId);
					else
						FillCombo(combo, items, m_controller->GetMicrophones(), m_controller->GetDefaultMicrophone(), selectedId);
				}
				catch (std::exception& exc)
				{
					ShowError(L"Cannot list the audio devices", exc);
				}
			}

			static std::string SelectedId(CComboBox& combo, const TAudioDeviceDescriptorList& items)
			{
				const int index = combo.GetCurSel();
				if (index <= 0 || size_t(index) >= items.size() || !items[size_t(index)])
					return std::string();   // default
				return items[size_t(index)]->GetId();
			}

			static IAudioDeviceDescriptorPtr SelectedDevice(CComboBox& combo, const TAudioDeviceDescriptorList& items)
			{
				const int index = combo.GetCurSel();
				if (index < 0 || size_t(index) >= items.size())
					return nullptr;
				return items[size_t(index)];
			}

			void ApplySpeaker()
			{
				if (!m_controller)
					return;
				try
				{
					m_controller->SelectSpeaker(SelectedDevice(m_speakerCombo, m_speakers));
				}
				catch (std::exception& exc)
				{
					ShowError(L"Cannot use this speaker", exc);
				}
			}

			void ApplyMicrophone()
			{
				if (!m_controller)
					return;
				try
				{
					m_controller->SelectMicrophone(SelectedDevice(m_micCombo, m_microphones));
					SetDlgItemText(IDC_MIC_STATUS, L"");
				}
				catch (std::exception& exc)
				{
					SetDlgItemText(IDC_MIC_STATUS, (L"Cannot open the microphone: " + Utf8ToWide(exc.what())).c_str());
				}
			}

			void UpdateTestUi(const CAudioTestController::SStatus& status)
			{
				wchar_t text[128] = {};
				switch (status.state)
				{
				case CAudioTestController::EState::Recording:
					swprintf_s(text, L"Recording... speak now (%.0f s left)", std::ceil(status.seconds));
					break;
				case CAudioTestController::EState::PlayingRecording:
					swprintf_s(text, L"Playing back your recording  %.1f / %.1f s", status.seconds, status.duration);
					break;
				case CAudioTestController::EState::PlayingTestSound:
					swprintf_s(text, L"Playing the test sound");
					break;
				case CAudioTestController::EState::RecordingPhrase:
					if (status.phraseSpeechDetected)
						swprintf_s(text, L"Recording... stops 3 s after you finish  (%.1f s)", status.phraseElapsed);
					else
						swprintf_s(text, L"Listening... start speaking  (%.1f s)", status.phraseElapsed);
					break;
				case CAudioTestController::EState::PlayingPhrase:
					swprintf_s(text, L"Playing back your phrase  %.1f / %.1f s", status.seconds, status.duration);
					break;
				case CAudioTestController::EState::PlayingClip:
					swprintf_s(text, L"Speaking the phrase  %.1f / %.1f s", status.seconds, status.duration);
					break;
				case CAudioTestController::EState::Idle:
					break;
				}

				const bool showResult = status.state != CAudioTestController::EState::Recording
					&& status.state != CAudioTestController::EState::RecordingPhrase
					&& status.state != CAudioTestController::EState::PlayingTestSound;

				// While playing back and afterwards: what was actually recorded.
				std::wstring summary;
				if (showResult && m_lastTest == ELastTest::Phrase && status.phrase.valid)
					summary = DescribePhrase(status.phrase);
				else if (showResult && m_lastTest == ELastTest::FiveSeconds && status.hasRecording)
				{
					wchar_t line[200] = {};
					if (status.recordedSeconds <= 0.0)
						swprintf_s(line, L"Nothing was recorded: the microphone delivered no audio.");
					else if (status.recordedPeak < CAudioTestController::SilenceThreshold)
						swprintf_s(line, L"Recorded %.1f s, but it is silent. Check that the microphone is not muted "
							L"and that Settings > Privacy > Microphone allows desktop apps.", status.recordedSeconds);
					else
						swprintf_s(line, L"Recorded %.1f s, peak %.0f dB.", status.recordedSeconds, 20.0 * std::log10(status.recordedPeak));
					summary = line;
				}

				std::wstring statusText = text;
				if (!summary.empty())
					statusText = statusText.empty() ? summary : statusText + L"\n" + summary;

				if (statusText != m_testStatusText)
				{
					SetDlgItemText(IDC_TEST_STATUS, statusText.c_str());
					m_testStatusText = statusText;
				}

				if (status.state != m_lastState)
				{
					typedef CAudioTestController::EState EState;
					const bool idle = status.state == EState::Idle;
					const bool fiveSeconds = status.state == EState::Recording || status.state == EState::PlayingRecording;
					const bool phrase = status.state == EState::RecordingPhrase || status.state == EState::PlayingPhrase;

					SetDlgItemText(IDC_TEST_RECORDING, fiveSeconds ? L"Stop" : L"Make a test recording");
					SetDlgItemText(IDC_RECORD_PHRASE, phrase ? L"Stop" : L"Record a phrase");
					GetDlgItem(IDC_TEST_RECORDING).EnableWindow(idle || fiveSeconds);
					GetDlgItem(IDC_RECORD_PHRASE).EnableWindow(idle || phrase);
					GetDlgItem(IDC_PLAY_TEST_SOUND).EnableWindow(idle);
					m_lastState = status.state;
				}
			}

			// "Phrase: 4.2 s, stopped on silence. 48000 Hz, 2 ch -> 16 kHz mono (soxr HQ), gain 2.1x."
			static std::wstring DescribePhrase(const CAudioTestController::SPhraseResult& phrase)
			{
				if (!phrase.error.empty())
					return L"Phrase recording failed: " + Utf8ToWide(phrase.error);

				wchar_t line[300] = {};
				swprintf_s(line, L"Phrase: %.1f s, stopped on %s. %u Hz, %u ch -> 16 kHz mono (%s), gain %.1fx.",
					phrase.seconds, Utf8ToWide(phrase.stopReason).c_str(),
					phrase.captureFormat.sampleRate, unsigned(phrase.captureFormat.channels),
					Utf8ToWide(phrase.resampler).c_str(), phrase.gain);
				std::wstring text = line;

				// What the voice detection saw, in dBFS.
				auto db = [](float v) { return v > 0.0f ? 20.0 * std::log10(v) : -99.0; };
				wchar_t levels[200] = {};
				swprintf_s(levels, L" Noise %.0f dBFS, speech %.0f dBFS, threshold %.0f dBFS.",
					db(phrase.noiseRms), db(phrase.speechRms), db(phrase.speechThreshold));
				text += levels;

				const float peak = phrase.rawPeak;
				if (!phrase.speechDetected)
					text += L" No speech was detected: speak louder or raise the microphone input volume.";
				else if (phrase.stopReason == "maximum length" && phrase.noiseRms > phrase.speechThreshold * 0.5f)
					text += L" The background noise is close to the threshold, so silence was never detected: raise the microphone input volume (Windows Sound settings) or reduce the noise.";
				else if (peak > 0.0f && peak < 0.1f)
					text += L" The input is quiet: raise the microphone input volume in Windows Sound settings.";
				if (phrase.resampler != "soxr HQ")
					text += L" Built without soxr: scores need it.";
				if (phrase.droppedFrames > 0)
					text += L" Audio was dropped (" + std::to_wstring(phrase.droppedFrames) + L" frames).";
				return text;
			}

			std::wstring GetWindowTextOf(int id)
			{
				CWindow window = GetDlgItem(id);
				std::wstring text(size_t(window.GetWindowTextLength()) + 1, L'\0');
				text.resize(size_t(window.GetWindowText(&text[0], int(text.size()))));
				return text;
			}

			// The selected voice's accent (before the voices load: the saved voice).
			bool British()
			{
				const std::string voice = SelectedVoice();
				return CTtsController::IsBritishVoice(voice.empty() ? m_settings.ttsVoice : voice);
			}

			core::phonetics::IPhonemizerPtr Phonemizer()
			{
				return British() ? m_british : m_american;
			}

			// "Expected (espeak-ng 1.52.0, en-us): h ə l o · h aʊ · ..." - the reference phones,
			// normalized like the recognizer's, words separated by a dot.
			void UpdateExpected()
			{
				std::wstring text;
				const core::phonetics::IPhonemizerPtr phonemizer = Phonemizer();
				if (!phonemizer)
					text = L"Expected phones: espeak-ng is not available - " + Utf8ToWide(m_phonemizerError);
				else
				{
					try
					{
						const core::phonetics::TWordPhonemes words = phonemizer->Phonemize(WideToUtf8(GetWindowTextOf(IDC_ASR_PHRASE)));
						std::string phones;
						size_t count = 0;
						for (const core::phonetics::SWordPhonemes& word : words)
						{
							if (word.phones.empty())
								continue;
							if (!phones.empty())
								phones += u8" \u00B7 ";
							for (size_t i = 0; i < word.phones.size(); ++i)
								phones += (i ? " " : "") + word.phones[i];
							count += word.phones.size();
						}
						text = L"Expected (espeak-ng " + Utf8ToWide(phonemizer->GetVersion()) + L", " + Utf8ToWide(phonemizer->GetVoice())
							+ L", " + std::to_wstring(count) + L" phones): " + Utf8ToWide(phones);
					}
					catch (const std::exception& exc)
					{
						text = L"Expected phones: " + Utf8ToWide(exc.what());
					}
				}
				SetDlgItemText(IDC_ASR_EXPECTED, text.c_str());
			}

			std::wstring GetModelPathText()
			{
				CWindow edit = GetDlgItem(IDC_ASR_MODEL_PATH);
				std::wstring text(size_t(edit.GetWindowTextLength()) + 1, L'\0');
				text.resize(size_t(edit.GetWindowText(&text[0], int(text.size()))));
				const size_t first = text.find_first_not_of(L" \t\"");
				const size_t last = text.find_last_not_of(L" \t\"");
				return first == std::wstring::npos ? std::wstring() : text.substr(first, last - first + 1);
			}

			void LoadModel()
			{
				m_settings.asrModelPath = WideToUtf8(GetModelPathText());
				if (m_recognition && !m_settings.asrModelPath.empty())
					m_recognition->LoadModel(m_settings.asrModelPath);
			}

			// Recognizes each new phrase as soon as it is recorded (while it plays back),
			// and shows the model state and what was heard.
			void UpdateRecognitionUi(const CAudioTestController::SStatus& audio)
			{
				typedef CRecognitionController::EState EState;
				if (!m_recognition)
					return;
				CRecognitionController::SStatus asr = m_recognition->GetStatus();

				if (audio.phrase.valid && audio.phrase.id != m_recognizedPhraseId && m_controller)
				{
					SUtterancePtr utterance = m_controller->GetLastPhrase();
					if (!utterance || !utterance->speechDetected)
						m_recognizedPhraseId = audio.phrase.id;   // nothing to recognize in this one
					else if (asr.state == EState::Ready && m_recognition->Recognize(utterance, audio.phrase.id, WideToUtf8(GetWindowTextOf(IDC_ASR_PHRASE))))
					{
						m_recognizedPhraseId = audio.phrase.id;
						asr = m_recognition->GetStatus();
					}
				}

				std::wstring state;
				switch (asr.state)
				{
				case EState::NoModel:
					if (!m_recognition->IsAvailable())
						state = L"Built without ONNX Runtime: put it in ThirdParty/onnxruntime and rebuild.";
					else if (!asr.error.empty())
						state = L"Cannot load the model: " + Utf8ToWide(asr.error);
					else
						state = L"No model loaded.";
					break;
				case EState::Loading:
					state = L"Loading the model...";
					break;
				case EState::Ready:
				case EState::Recognizing:
				{
					wchar_t line[300] = {};
					swprintf_s(line, L"Model: %s (loaded in %.1f s)%s", Utf8ToWide(asr.modelName).c_str(), asr.loadSeconds,
						asr.state == EState::Recognizing ? L" - recognizing..." : L"");
					state = line;
					break;
				}
				}

				std::wstring heard;
				if (asr.resultId > m_firstResultId)
				{
					if (!asr.error.empty() && asr.state != EState::NoModel)
						heard = L"Recognition failed: " + Utf8ToWide(asr.error);
					else
					{
						wchar_t line[200] = {};
						swprintf_s(line, L"Heard (%u phones, confidence %.2f, %.2f s for %.1f s of audio): ",
							unsigned(asr.phoneCount), asr.meanConfidence, asr.processingSeconds, asr.audioSeconds);
						// normalized like the expected phones, so the two lines compare directly
						std::vector<std::string> tokens;
						size_t start = 0;
						while (start < asr.heard.size())
						{
							size_t end = asr.heard.find(' ', start);
							if (end == std::string::npos)
								end = asr.heard.size();
							if (end > start)
								tokens.push_back(asr.heard.substr(start, end - start));
							start = end + 1;
						}
						std::string normalized;
						for (const std::string& phone : core::phonetics::NormalizeRecognized(tokens))
							normalized += (normalized.empty() ? "" : " ") + phone;
						heard = line + (normalized.empty() ? std::wstring(L"nothing") : Utf8ToWide(normalized));
						if (!asr.savedWav.empty())
						{
							const std::wstring saved = Utf8ToWide(asr.savedWav);
							heard += L"  [saved " + saved.substr(saved.find_last_of(L"\\/") + 1) + L"]";
						}
					}
				}

				if (state != m_asrStateText)
				{
					SetDlgItemText(IDC_ASR_STATUS, state.c_str());
					m_asrStateText = state;
				}
				if (heard != m_asrHeardText)
				{
					SetDlgItemText(IDC_ASR_HEARD, heard.c_str());
					m_asrHeardText = heard;
				}
				if (asr.resultId > m_firstResultId && asr.resultId != m_scoredResultId)
				{
					m_scoredResultId = asr.resultId;
					const std::wstring score = ScoreText(asr);
					if (score != m_scoreText)
					{
						SetDlgItemText(IDC_ASR_SCORE, score.c_str());
						m_scoreText = score;
					}
				}

				const bool busy = asr.state == EState::Loading || asr.state == EState::Recognizing;
				const bool available = m_recognition->IsAvailable();
				GetDlgItem(IDC_ASR_MODEL_PATH).EnableWindow(available && !busy);
				GetDlgItem(IDC_ASR_BROWSE).EnableWindow(available && !busy);
				GetDlgItem(IDC_ASR_LOAD).EnableWindow(available && !busy);
				GetDlgItem(IDC_ASR_RECOGNIZE).EnableWindow(asr.state == EState::Ready && m_controller && m_controller->GetLastPhrase() != nullptr);
			}

			// "Score 87.3 - grade 4+ (92%), passed | phones 91.0, recall 0.86 | distance 0.071 (good 0.066, bad 0.31)"
			// "Words: Hello, ✓  how ✓  are ~  you ✗"   (✓ good, ~ ok, ✗ needs work)
			// "Work on: θ (think) 1.25 x2,  r (red) 1.00"
			std::wstring ScoreText(const CRecognitionController::SStatus& asr)
			{
				if (!asr.error.empty())
					return std::wstring();
				const core::phonetics::IPhonemizerPtr phonemizer = Phonemizer();
				if (!phonemizer)
					return L"No score: espeak-ng is not available.";
				try
				{
					const core::phonetics::TWordPhonemes words = phonemizer->Phonemize(WideToUtf8(GetWindowTextOf(IDC_ASR_PHRASE)));
					size_t phones = 0;
					for (const core::phonetics::SWordPhonemes& word : words)
						phones += word.phones.size();
					if (phones == 0)
						return L"No score: the phrase has no phones.";
					core::scoring::SScoreOptions options;
					std::wstring anchor = L"calibrated anchor (press Speak for the TTS anchor)";
					if (m_tts)
					{
						const CTtsController::SStatus tts = m_tts->GetStatus();
						// the anchor counts for the phrase it was spoken for, in the accent scored
						if (tts.ceilingReady && !tts.ceilingPhones.empty() && tts.text == WideToUtf8(GetWindowTextOf(IDC_ASR_PHRASE))
							&& CTtsController::IsBritishVoice(tts.voice) == British())
						{
							options.ceilingPhones = tts.ceilingPhones;
							anchor = L"TTS anchor (" + Utf8ToWide(tts.voice) + L")";
						}
					}
					const core::scoring::SPronunciationResult r = m_scorer->Score(words, asr.phones, options);

					wchar_t line[400] = {};
					swprintf_s(line, L"Score %.1f - grade %s (%.0f%%), %s  |  phones %.1f, recall %.2f  |  distance %.3f (good %.3f, bad %.3f)%s",
						r.score, Utf8ToWide(r.gradeLabel).c_str(), r.displayPercent, r.passed ? L"passed" : L"try again",
						r.phonemeScore, r.recall, r.perPhoneDistance, r.goodAnchor, r.badBaseline,
						r.overproduction > 0 ? L"  |  too many phones" : L"");
					std::wstring text = line;
					text += L"  |  " + anchor;

					text += L"\nWords:";
					for (const core::scoring::SWordScore& word : r.words)
					{
						if (word.expected.empty())
							continue;
						const wchar_t* mark = word.level == core::scoring::EWordLevel::Good ? L"\u2713"
							: word.level == core::scoring::EWordLevel::Ok ? L"~" : L"\u2717";
						text += L"  " + Utf8ToWide(word.word) + L" " + mark;
					}
					if (!r.weakPhones.empty())
					{
						text += L"\nWork on:";
						for (size_t i = 0; i < r.weakPhones.size(); ++i)
						{
							const core::scoring::SWeakPhone& weak = r.weakPhones[i];
							swprintf_s(line, L" %.2f", weak.severity);
							text += (i == 0 ? L" " : L",  ") + Utf8ToWide(weak.phone);
							if (!weak.exampleWord.empty())
								text += L" (" + Utf8ToWide(weak.exampleWord) + L")";
							text += line;
							if (weak.occurrences > 1)
								text += L" x" + std::to_wstring(weak.occurrences);
						}
					}
					return text;
				}
				catch (const std::exception& exc)
				{
					return L"No score: " + Utf8ToWide(exc.what());
				}
			}

			std::string SelectedVoice()
			{
				const int index = m_voiceCombo.IsWindow() ? m_voiceCombo.GetCurSel() : CB_ERR;
				return index >= 0 && size_t(index) < m_voiceIds.size() ? m_voiceIds[size_t(index)] : std::string();
			}

			// Kokoro: the voice list once loaded, the Speak button, playing each new clip, and
			// rescoring when the TTS take's phones (the ceiling anchor) arrive.
			void UpdateTtsUi(const CAudioTestController::SStatus& audio)
			{
				if (!m_tts)
					return;
				typedef CTtsController::EState EState;
				const CTtsController::SStatus tts = m_tts->GetStatus();

				if (m_voiceIds.empty() && !tts.voices.empty())
				{
					int selected = 0;
					for (const core::tts::SVoice& voice : tts.voices)
					{
						const int index = m_voiceCombo.AddString(Utf8ToWide(voice.name).c_str());
						m_voiceIds.push_back(voice.id);
						if (voice.id == m_settings.ttsVoice)
							selected = index;
					}
					m_voiceCombo.SetCurSel(selected);
					UpdateExpected();   // the accent may differ from the saved voice's guess
				}

				if (tts.clipId != m_ttsClipId)
				{
					m_ttsClipId = tts.clipId;
					if (tts.clip && !tts.clip->samples.empty() && m_controller)
					{
						try
						{
							m_controller->PlayClip(tts.clip);
						}
						catch (const std::exception& exc)
						{
							ShowError(L"Cannot play the phrase", exc);
						}
					}
				}
				const uint32_t ceilingId = tts.ceilingReady ? tts.clipId : 0;
				if (ceilingId != m_ttsCeilingId)
				{
					m_ttsCeilingId = ceilingId;
					m_scoredResultId = 0;   // rescore the last take with the TTS anchor
				}

				std::wstring text;
				switch (tts.state)
				{
				case EState::NoModel:
					if (!m_tts->IsAvailable())
						text = L"No TTS: built without ONNX Runtime.";
					else if (!tts.error.empty())
						text = L"Kokoro: " + Utf8ToWide(tts.error) + L"  (Models > Download models, or tools\\download_kokoro.bat)";
					else
						text = L"Kokoro is not loaded.";
					break;
				case EState::Loading:
					text = L"Loading Kokoro...";
					break;
				case EState::Speaking:
					text = L"Speaking...";
					break;
				case EState::Ready:
				{
					wchar_t line[200] = {};
					if (tts.clip)
						swprintf_s(line, L"%.1f s of speech in %.1f s%s", tts.clip->DurationSeconds(), tts.synthesisSeconds,
							tts.ceilingReady ? L", anchor ready" : L"");
					else
						swprintf_s(line, L"Kokoro ready (%.1f s)", tts.loadSeconds);
					text = line;
					if (!tts.error.empty())
						text += L" - " + Utf8ToWide(tts.error);
					break;
				}
				}
				if (text != m_ttsText)
				{
					SetDlgItemText(IDC_TTS_STATUS, text.c_str());
					m_ttsText = text;
				}
				const bool audioIdle = audio.state == CAudioTestController::EState::Idle;
				GetDlgItem(IDC_TTS_SPEAK).EnableWindow(tts.state == EState::Ready && audioIdle);
				GetDlgItem(IDC_TTS_VOICE).EnableWindow(tts.state == EState::Ready);
			}

			void ShowError(const wchar_t* title, const std::exception& exc)
			{
				MessageBox(Utf8ToWide(exc.what()).c_str(), title, MB_OK | MB_ICONWARNING);
			}

		private:
			IAudioDeviceFactoryPtr m_deviceFactory;
			CRecognitionController* m_recognition = nullptr;   // owned by the main window
			CTtsController* m_tts = nullptr;                   // owned by the main window
			CComboBox m_voiceCombo;
			std::vector<std::string> m_voiceIds;               // parallel to the voice combo
			uint32_t m_ttsClipId = 0;                          // the last clip played
			uint32_t m_ttsCeilingId = 0;                       // the clip whose anchor the score uses
			std::wstring m_ttsText;
			SAudioSettings m_settings;
			std::unique_ptr<CAudioTestController> m_controller;

			CComboBox m_speakerCombo;
			CComboBox m_micCombo;
			CProgressBarCtrl m_levelBar;
			TAudioDeviceDescriptorList m_speakers;      // parallel to the combo items
			TAudioDeviceDescriptorList m_microphones;
			int m_levelShown = 0;
			std::wstring m_testStatusText;
			CAudioTestController::EState m_lastState = CAudioTestController::EState::Idle;

			enum class ELastTest
			{
				None,
				FiveSeconds,
				Phrase
			};
			ELastTest m_lastTest = ELastTest::None;   // which result the status line shows

			uint32_t m_recognizedPhraseId = 0;   // last phrase handed to the recognizer
			uint32_t m_firstResultId = 0;        // recognition results up to this one are from earlier dialogs
			std::wstring m_asrStateText;
			std::wstring m_asrHeardText;
			uint32_t m_scoredResultId = 0;       // the recognition result the score lines show
			std::wstring m_scoreText;
			core::scoring::IPronunciationScorerPtr m_scorer;
			core::phonetics::IPhonemizerPtr m_american;   // espeak en-us
			core::phonetics::IPhonemizerPtr m_british;    // espeak en-gb
			std::string m_phonemizerError;
		};
	}
}
