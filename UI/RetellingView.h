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
class QTextBrowser;
class QTimer;

namespace LanguageTrainer
{
	namespace ui
	{
		// The Retelling exercise:
		//
		//   The text  [ pasted text                                 ]   [x] Hide the text while I retell
		//   [Listen] [Record] [My recording]                         Check with [Key words v]
		//   microphone level, what is happening
		//   72%  Good     84 words, 96 a minute, 3 of 4 sentences told
		//   what was heard; the text sentence by sentence: told, partly told, missed (and which words)
		//
		// The user reads or hears the text, then tells it in their own words; the recording is
		// turned into text and compared with the original.
		// Keys (while the view is shown): Space or Ctrl+R record / stop, Ctrl+L listen,
		// Ctrl+P my recording. Space types a space while the text is being edited.
		class CRetellingView : public QWidget
		{
			Q_OBJECT

		public:
			// 'core' outlives the view. The exercise is not open yet: call Open().
			explicit CRetellingView(IAppBridge& core, QWidget* parent = nullptr);
			~CRetellingView() override;

			void Open();           // (re)opens the exercise; a failure is shown in the view
			void Close();          // stops it and frees the microphone; the text is kept
			void StopActivity();   // the view is left: stops a recording, the reading or the playback

		signals:
			void modelSettingsRequested();

		private slots:
			void OnListen();
			void OnRecord();
			void OnPlayTake();
			void OnRetry();
			void OnCheckChanged(int index);
			void OnTimer();

		private:
			void ApplyText();
			void ShowStatus(const SRetellingStatus& status);
			void ShowResult();
			void ShowNote(const QString& text, bool problem);
			static QString Colour(ETone tone);

		private:
			enum { TimerMs = 50 };

			IAppBridge& m_core;
			std::unique_ptr<IRetelling> m_retelling;   // null: closed, or it could not be opened

			QLabel* m_notice = nullptr;
			QStackedWidget* m_textPages = nullptr;     // the editor, or "the text is hidden"
			QPlainTextEdit* m_text = nullptr;
			QCheckBox* m_hideText = nullptr;
			QPushButton* m_listen = nullptr;
			QPushButton* m_record = nullptr;           // Record / Stop
			QPushButton* m_playTake = nullptr;
			QPushButton* m_retry = nullptr;
			QComboBox* m_check = nullptr;              // how a retelling is judged
			QProgressBar* m_level = nullptr;           // the microphone, or how far the judging is
			QLabel* m_activity = nullptr;
			QLabel* m_note = nullptr;
			QLabel* m_score = nullptr;
			QLabel* m_verdict = nullptr;
			QLabel* m_stats = nullptr;
			QTextBrowser* m_details = nullptr;
			QTimer* m_timer = nullptr;

			QString m_openError;
			bool m_stopShown = false;
			uint64_t m_resultId = ~uint64_t(0);
			uint64_t m_messageId = 0;
		};
	}
}
