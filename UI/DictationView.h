#pragma once

#include "CoreBridge.h"

#include <QWidget>

#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;

namespace LanguageTrainer
{
	namespace ui
	{
		// The Dictation exercise:
		//
		//   Your text  [ pasted text                                        ]
		//   Voice [v]  Speed [v]
		//   Dictation: Speed [v]  Say each part [v]  Pause to write [v]  [x] Hide the text
		//              Pause after each word [v]  [x] Say the punctuation marks
		//   [Listen] [Dictation] [Stop]
		//   what is being read: sentence 3 of 12, part 2 of 3
		//
		// Listen reads the text at the usual pace. Dictation reads it the way a teacher does:
		// part by part, slowly and repeated, a pause after every word, the punctuation marks
		// by name, and time to write after each part.
		// Keys (while the view is shown): Ctrl+L listen, Ctrl+D dictation, Esc stop.
		class CDictationView : public QWidget
		{
			Q_OBJECT

		public:
			// 'core' outlives the view. The exercise is not open yet: call Open().
			explicit CDictationView(IAppBridge& core, QWidget* parent = nullptr);
			~CDictationView() override;

			void Open();          // (re)opens the exercise; a failure is shown in the view
			void Close();         // stops the reading; the text is kept
			void StopReading();   // the view is left

		signals:
			void modelSettingsRequested();

		private slots:
			void OnListen();
			void OnDictate();
			void OnStop();
			void OnRetry();
			void OnVoiceChanged(int index);
			void OnSetupChanged();
			void OnTimer();

		private:
			void Start(bool dictate);
			void FillVoices();
			void ShowSetup();
			void ShowNote(const QString& text, bool problem);

		private:
			enum { TimerMs = 100 };

			IAppBridge& m_core;
			std::unique_ptr<IDictation> m_dictation;   // null: closed, or it could not be opened

			QLabel* m_notice = nullptr;
			QStackedWidget* m_textPages = nullptr;     // the editor, or "the text is hidden"
			QPlainTextEdit* m_text = nullptr;
			QComboBox* m_voice = nullptr;
			QComboBox* m_speed = nullptr;
			QComboBox* m_dictationSpeed = nullptr;
			QComboBox* m_repeats = nullptr;
			QComboBox* m_pause = nullptr;
			QComboBox* m_wordPause = nullptr;
			QCheckBox* m_punctuation = nullptr;
			QCheckBox* m_hideText = nullptr;
			QPushButton* m_listen = nullptr;
			QPushButton* m_dictate = nullptr;
			QPushButton* m_stop = nullptr;
			QPushButton* m_retry = nullptr;
			QProgressBar* m_progress = nullptr;        // sentences read
			QLabel* m_activity = nullptr;
			QLabel* m_note = nullptr;
			QTimer* m_timer = nullptr;

			QString m_openError;
			bool m_wasReading = false;
			bool m_canSpeakPunctuation = false;
		};
	}
}
