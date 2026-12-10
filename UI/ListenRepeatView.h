#pragma once

#include "CoreBridge.h"

#include <QHash>
#include <QWidget>

#include <memory>

class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTextBrowser;
class QTimer;
class QUrl;

namespace LanguageTrainer
{
	namespace ui
	{
		// The Listen, Repeat exercise:
		//
		//   Your text  [ pasted text                              ]   This session
		//   Voice [v]  Speed [v]
		//   the phrase, large                                        average, history
		//   [Listen] [Slowly] [Record] [Play my recording] [Next phrase]
		//   microphone level, what is happening
		//   the mark, the words by colour; word by word the expected and the heard sounds;
		//   what to work on
		//
		// Keys (while the view is shown): Space or Ctrl+R record / stop, Ctrl+L listen,
		// Ctrl+Shift+L slowly, Ctrl+P my recording, Ctrl+N next phrase. Space types a space
		// while the text is being edited.
		//
		// The exercise holds the microphone and the speaker while it is open: the window
		// closes it around the settings dialogs and a language change (Close / Open).
		class CListenRepeatView : public QWidget
		{
			Q_OBJECT

		public:
			// 'core' outlives the view. The exercise is not open yet: call Open().
			explicit CListenRepeatView(IAppBridge& core, QWidget* parent = nullptr);
			~CListenRepeatView() override;

			void Open();    // (re)starts the exercise; a failure is shown in the view
			void Close();   // stops it and frees the devices; the text is kept
			void StopActivity();   // the view is left: stops a recording or what plays

		signals:
			void modelSettingsRequested();

		private slots:
			void OnNext();
			void OnListen();
			void OnSlowly();
			void OnRecord();
			void OnPlayTake();
			void OnRetry();
			void OnVoiceChanged(int index);
			void OnSpeedChanged(int index);
			void OnWordClicked(const QString& link);
			void OnWordHovered(const QString& link);
			void OnDetailsLink(const QUrl& link);
			void OnHistoryActivated(QListWidgetItem* item);
			void OnTimer();

		private:
			bool ApplyText();
			void FillVoices();
			void ShowSpeed();
			void ShowStatus(const SPracticeStatus& status);
			void ShowResult();
			void ShowHistory();
			void ShowNote(const QString& text, bool problem);
			static QString Colour(ETone tone);

		private:
			enum { TimerMs = 50 };

			IAppBridge& m_core;
			std::unique_ptr<IPracticeSession> m_session;   // null: closed, or it could not be opened

			QLabel* m_notice = nullptr;         // missing models, with a link to the settings
			QPlainTextEdit* m_text = nullptr;
			QComboBox* m_voice = nullptr;
			QComboBox* m_speed = nullptr;
			QLabel* m_phrase = nullptr;
			QLabel* m_words = nullptr;          // the phrase's words by colour; a click speaks one
			QPushButton* m_listen = nullptr;
			QPushButton* m_slowly = nullptr;
			QPushButton* m_record = nullptr;    // Record / Stop
			QPushButton* m_playTake = nullptr;
			QPushButton* m_next = nullptr;      // Start / Next phrase
			QPushButton* m_retry = nullptr;     // after a failure
			QProgressBar* m_level = nullptr;
			QLabel* m_activity = nullptr;       // "Recording 2.1 s"
			QLabel* m_note = nullptr;           // the last notice or error
			QLabel* m_mark = nullptr;
			QLabel* m_verdict = nullptr;
			QLabel* m_workOn = nullptr;         // the sounds to practise
			QTextBrowser* m_details = nullptr;  // word by word: expected and heard sounds; what to work on
			QLabel* m_stats = nullptr;
			QListWidget* m_history = nullptr;
			QTimer* m_timer = nullptr;

			QHash<QString, QString> m_wordDetails;   // link -> "expected ..., heard ..."
			QString m_openError;                // why Open() failed
			bool m_stopShown = false;           // m_record says "Stop"
			uint64_t m_phraseId = ~uint64_t(0);
			uint64_t m_resultId = ~uint64_t(0);
			uint64_t m_historyRevision = ~uint64_t(0);
			uint64_t m_messageId = 0;
		};
	}
}
