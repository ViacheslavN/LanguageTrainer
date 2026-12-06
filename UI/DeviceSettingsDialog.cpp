#include "DeviceSettingsDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <exception>

namespace LanguageTrainer
{
	namespace ui
	{
		CDeviceSettingsDialog::CDeviceSettingsDialog(std::unique_ptr<IDeviceSettings> settings, QWidget* parent)
			: QDialog(parent)
			, m_settings(std::move(settings))
		{
			setWindowTitle(tr("Device settings"));
			setMinimumWidth(520);

			// -- speaker --
			QGroupBox* speakerBox = new QGroupBox(tr("Speaker"));
			QHBoxLayout* speakerRow = new QHBoxLayout(speakerBox);
			m_speakers = new QComboBox;
			m_speakers->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
			m_testSound = new QPushButton(tr("Play test sound"));
			speakerRow->addWidget(m_speakers, 1);
			speakerRow->addWidget(m_testSound);

			// -- microphone --
			QGroupBox* microphoneBox = new QGroupBox(tr("Microphone"));
			QGridLayout* microphone = new QGridLayout(microphoneBox);
			m_microphones = new QComboBox;
			m_microphones->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
			m_meter = new QProgressBar;
			m_meter->setRange(0, MeterRange);
			m_meter->setTextVisible(false);
			m_meter->setFixedHeight(12);
			m_testRecording = new QPushButton(tr("Test recording"));
			m_state = new QLabel;
			m_state->setWordWrap(true);
			microphone->addWidget(m_microphones, 0, 0, 1, 2);
			microphone->addWidget(new QLabel(tr("Level")), 1, 0);
			microphone->addWidget(m_meter, 1, 1);
			microphone->addWidget(m_testRecording, 2, 0);
			microphone->addWidget(m_state, 2, 1);
			microphone->setColumnStretch(1, 1);

			m_message = new QLabel;
			m_message->setWordWrap(true);
			m_message->setMinimumHeight(fontMetrics().lineSpacing() * 2);
			m_message->setAlignment(Qt::AlignLeft | Qt::AlignTop);

			QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
			QPushButton* refresh = buttons->addButton(tr("Refresh devices"), QDialogButtonBox::ResetRole);

			QVBoxLayout* layout = new QVBoxLayout(this);
			layout->addWidget(speakerBox);
			layout->addWidget(microphoneBox);
			layout->addWidget(m_message);
			layout->addWidget(buttons);

			connect(m_speakers, &QComboBox::currentIndexChanged, this, &CDeviceSettingsDialog::OnSpeakerChanged);
			connect(m_microphones, &QComboBox::currentIndexChanged, this, &CDeviceSettingsDialog::OnMicrophoneChanged);
			connect(m_testSound, &QPushButton::clicked, this, &CDeviceSettingsDialog::OnTestSound);
			connect(m_testRecording, &QPushButton::clicked, this, &CDeviceSettingsDialog::OnTestRecording);
			connect(refresh, &QPushButton::clicked, this, &CDeviceSettingsDialog::OnRefresh);
			connect(buttons, &QDialogButtonBox::accepted, this, &CDeviceSettingsDialog::accept);
			connect(buttons, &QDialogButtonBox::rejected, this, &CDeviceSettingsDialog::reject);

			// The buttons change their text ("Stop") while a test runs: keep their width.
			m_testSound->setMinimumWidth(m_testSound->sizeHint().width());
			m_testRecording->setMinimumWidth(m_testRecording->sizeHint().width());

			FillDevices();

			m_timer = new QTimer(this);
			connect(m_timer, &QTimer::timeout, this, &CDeviceSettingsDialog::OnTimer);
			m_timer->start(TimerMs);
			OnTimer();
		}

		CDeviceSettingsDialog::~CDeviceSettingsDialog() = default;

		// ---- the lists ---------------------------------------------------------------------

		// "System default" first (id ""), then the devices. 'wanted' is selected when it is
		// present; otherwise the system default, and 'missing' says a saved device is gone.
		void CDeviceSettingsDialog::Fill(QComboBox* combo, const std::vector<SDeviceChoice>& devices, const QString& wanted, bool* missing)
		{
			combo->clear();
			QString defaultName;
			for (const SDeviceChoice& device : devices)
			{
				if (device.isDefault)
					defaultName = QString::fromStdString(device.name);
			}
			combo->addItem(defaultName.isEmpty() ? tr("System default") : tr("System default (%1)").arg(defaultName), QString());
			int selected = 0;
			for (const SDeviceChoice& device : devices)
			{
				const QString id = QString::fromStdString(device.id);
				combo->addItem(QString::fromStdString(device.name), id);
				if (!wanted.isEmpty() && id == wanted)
					selected = combo->count() - 1;
			}
			*missing = !wanted.isEmpty() && selected == 0;
			combo->setCurrentIndex(selected);
			combo->setEnabled(!devices.empty());
		}

		// Reads the device lists, keeps the current choice (the saved one the first time)
		// and opens the chosen devices for the tests.
		void CDeviceSettingsDialog::FillDevices()
		{
			const bool first = m_speakers->count() == 0;
			const QString speaker = first ? QString::fromStdString(m_settings->GetSavedSpeakerId()) : m_speakers->currentData().toString();
			const QString microphone = first ? QString::fromStdString(m_settings->GetSavedMicrophoneId()) : m_microphones->currentData().toString();

			bool speakerMissing = false;
			bool microphoneMissing = false;
			m_filling = true;
			try
			{
				Fill(m_speakers, m_settings->GetSpeakers(), speaker, &speakerMissing);
				Fill(m_microphones, m_settings->GetMicrophones(), microphone, &microphoneMissing);
			}
			catch (const std::exception& exc)
			{
				m_filling = false;
				ShowMessage(tr("The devices could not be listed: %1").arg(QString::fromUtf8(exc.what())), true);
				return;
			}
			m_filling = false;

			ShowMessage(QString(), false);
			SelectSpeaker();
			SelectMicrophone();
			if (m_message->text().isEmpty() && (speakerMissing || microphoneMissing))
			{
				ShowMessage(speakerMissing && microphoneMissing ? tr("The saved speaker and microphone are not connected; the system defaults are selected.")
					: speakerMissing ? tr("The saved speaker is not connected; the system default is selected.")
					: tr("The saved microphone is not connected; the system default is selected."), false);
			}
		}

		void CDeviceSettingsDialog::SelectSpeaker()
		{
			m_speakerReady = false;
			try
			{
				m_settings->SelectSpeaker(m_speakers->currentData().toString().toStdString());
				m_speakerReady = true;
			}
			catch (const std::exception& exc)
			{
				ShowMessage(tr("Speaker: %1").arg(QString::fromUtf8(exc.what())), true);
			}
		}

		void CDeviceSettingsDialog::SelectMicrophone()
		{
			m_microphoneReady = false;
			m_microphoneError.clear();
			try
			{
				m_settings->SelectMicrophone(m_microphones->currentData().toString().toStdString());
				m_microphoneReady = true;
			}
			catch (const std::exception& exc)
			{
				ShowMessage(tr("Microphone: %1").arg(QString::fromUtf8(exc.what())), true);
			}
		}

		void CDeviceSettingsDialog::OnSpeakerChanged(int /*index*/)
		{
			if (m_filling)
				return;
			ShowMessage(QString(), false);
			SelectSpeaker();
			OnTimer();
		}

		void CDeviceSettingsDialog::OnMicrophoneChanged(int /*index*/)
		{
			if (m_filling)
				return;
			ShowMessage(QString(), false);
			SelectMicrophone();
			OnTimer();
		}

		void CDeviceSettingsDialog::OnRefresh()
		{
			FillDevices();
			OnTimer();
		}

		// ---- the tests ---------------------------------------------------------------------

		// "Play test sound", or "Stop" while it plays.
		void CDeviceSettingsDialog::OnTestSound()
		{
			try
			{
				if (m_lastState == SDeviceTestStatus::EState::PlayingTestSound)
					m_settings->StopTest();
				else
				{
					ShowMessage(QString(), false);
					m_settings->PlayTestSound();
				}
			}
			catch (const std::exception& exc)
			{
				ShowMessage(tr("Speaker: %1").arg(QString::fromUtf8(exc.what())), true);
			}
			OnTimer();
		}

		// "Test recording", or "Stop" while it records or plays back.
		void CDeviceSettingsDialog::OnTestRecording()
		{
			try
			{
				if (m_lastState == SDeviceTestStatus::EState::Recording || m_lastState == SDeviceTestStatus::EState::PlayingRecording)
					m_settings->StopTest();
				else
				{
					ShowMessage(QString(), false);
					m_settings->StartTestRecording(TestSeconds);
				}
			}
			catch (const std::exception& exc)
			{
				ShowMessage(tr("Test recording: %1").arg(QString::fromUtf8(exc.what())), true);
			}
			OnTimer();
		}

		void CDeviceSettingsDialog::OnTimer()
		{
			SDeviceTestStatus status;
			try
			{
				status = m_settings->GetStatus();
			}
			catch (const std::exception& exc)
			{
				ShowMessage(QString::fromUtf8(exc.what()), true);
			}

			// The meter: peak in dB, -60..0, rising at once and falling slowly.
			const double db = status.level > 0.0f ? 20.0 * std::log10(double(status.level)) : -100.0;
			const double level = (std::min)(1.0, (std::max)(0.0, (db + 60.0) / 60.0));
			m_shownLevel = (std::max)(level, m_shownLevel * 0.85);
			m_meter->setValue(m_microphoneReady ? int(m_shownLevel * MeterRange) : 0);

			// The microphone stopped by itself (unplugged): say so once.
			const QString microphoneError = QString::fromStdString(status.microphoneError);
			if (microphoneError != m_microphoneError)
			{
				m_microphoneError = microphoneError;
				if (!microphoneError.isEmpty())
				{
					m_microphoneReady = false;
					ShowMessage(tr("The microphone stopped: %1. Choose a microphone or press Refresh devices.").arg(microphoneError), true);
				}
			}

			typedef SDeviceTestStatus::EState EState;
			const bool recordingTest = status.state == EState::Recording || status.state == EState::PlayingRecording;
			QString state;
			switch (status.state)
			{
			case EState::Recording:
				state = tr("Recording: say something... %1 s left").arg(int(std::ceil(status.seconds)));
				break;
			case EState::PlayingRecording:
				state = tr("Playing your recording...");
				break;
			case EState::PlayingTestSound:
			case EState::Idle:
				if (!status.hasRecording)
					state = tr("Records %1 seconds and plays them back.").arg(int(TestSeconds));
				else if (status.recordingSilent)
					state = tr("Nothing was heard in the recording. Check the microphone and its volume in the system settings.");
				else
					state = tr("If you heard yourself, the microphone and the speaker work.");
				break;
			}
			if (state != m_state->text())
				m_state->setText(state);

			const QString soundText = status.state == EState::PlayingTestSound ? tr("Stop") : tr("Play test sound");
			if (soundText != m_testSound->text())
				m_testSound->setText(soundText);
			const QString recordingText = recordingTest ? tr("Stop") : tr("Test recording");
			if (recordingText != m_testRecording->text())
				m_testRecording->setText(recordingText);
			m_testSound->setEnabled(m_speakerReady && !recordingTest);
			m_testRecording->setEnabled(recordingTest || (m_speakerReady && m_microphoneReady));
			m_lastState = status.state;
		}

		void CDeviceSettingsDialog::ShowMessage(const QString& text, bool problem)
		{
			m_message->setText(text);
			m_message->setStyleSheet(problem ? QStringLiteral("color: #c62828;") : QString());
		}

		// ---- closing -----------------------------------------------------------------------

		void CDeviceSettingsDialog::accept()
		{
			m_timer->stop();
			try
			{
				m_settings->Save();
			}
			catch (const std::exception& exc)
			{
				ShowMessage(tr("The settings could not be saved: %1").arg(QString::fromUtf8(exc.what())), true);
				return;   // the dialog stays; Cancel closes it
			}
			QDialog::accept();
		}

		void CDeviceSettingsDialog::reject()
		{
			m_timer->stop();
			try
			{
				m_settings->StopTest();
			}
			catch (const std::exception&)
			{
			}
			QDialog::reject();
		}
	}
}
