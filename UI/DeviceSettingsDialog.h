#pragma once

#include "CoreBridge.h"

#include <QDialog>

#include <memory>

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;

namespace LanguageTrainer
{
	namespace ui
	{
		// Device settings: choose the speaker and the microphone and try them.
		//
		//   Speaker      [ list                     v ]  [Play test sound]
		//   Microphone   [ list                     v ]
		//   Level        [#########              ]        (live)
		//                [Test recording]  records 5 seconds and plays them back
		//
		// The selected microphone is open while the dialog is, so the meter moves as soon
		// as you speak. Nothing changes in the application until Save.
		class CDeviceSettingsDialog : public QDialog
		{
			Q_OBJECT

		public:
			CDeviceSettingsDialog(std::unique_ptr<IDeviceSettings> settings, QWidget* parent = nullptr);
			~CDeviceSettingsDialog() override;

			void accept() override;   // Save
			void reject() override;

		private slots:
			void OnSpeakerChanged(int index);
			void OnMicrophoneChanged(int index);
			void OnTestSound();
			void OnTestRecording();
			void OnRefresh();
			void OnTimer();

		private:
			void FillDevices();
			void Fill(QComboBox* combo, const std::vector<SDeviceChoice>& devices, const QString& wanted, bool* missing);
			void SelectSpeaker();
			void SelectMicrophone();
			void ShowMessage(const QString& text, bool problem);

		private:
			enum { TestSeconds = 5, TimerMs = 50, MeterRange = 1000 };

			std::unique_ptr<IDeviceSettings> m_settings;
			QComboBox* m_speakers = nullptr;
			QComboBox* m_microphones = nullptr;
			QPushButton* m_testSound = nullptr;
			QPushButton* m_testRecording = nullptr;
			QProgressBar* m_meter = nullptr;
			QLabel* m_state = nullptr;      // what the test is doing
			QLabel* m_message = nullptr;    // errors and notes
			QTimer* m_timer = nullptr;

			bool m_speakerReady = false;
			bool m_microphoneReady = false;
			bool m_filling = false;
			double m_shownLevel = 0.0;      // the meter, with a slow fall
			SDeviceTestStatus::EState m_lastState = SDeviceTestStatus::EState::Idle;
			QString m_microphoneError;
		};
	}
}
