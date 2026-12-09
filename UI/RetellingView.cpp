#include "RetellingView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>

namespace LanguageTrainer
{
	namespace ui
	{
		namespace
		{
			QFont Scaled(QFont font, double factor, bool bold)
			{
				font.setPointSizeF(font.pointSizeF() * factor);
				font.setBold(bold);
				return font;
			}
		}

		CRetellingView::CRetellingView(IAppBridge& core, QWidget* parent)
			: QWidget(parent)
			, m_core(core)
		{
			QLabel* heading = new QLabel(tr("Retelling"));
			heading->setFont(Scaled(heading->font(), 1.6, true));

			m_notice = new QLabel;
			m_notice->setWordWrap(true);
			m_notice->setStyleSheet(QStringLiteral("QLabel { background: #fff4d6; color: #5c4400; border: 1px solid #e6c766; border-radius: 4px; padding: 6px; }"));
			m_notice->setVisible(false);
			connect(m_notice, &QLabel::linkActivated, this, [this](const QString&) { emit modelSettingsRequested(); });

			// -- the text, or a cover over it while it is retold --
			m_text = new QPlainTextEdit;
			m_text->setPlaceholderText(tr("Paste the text here. Read it or listen to it, then press Record and tell it in your own words."));
			m_text->setTabChangesFocus(true);
			QLabel* cover = new QLabel(tr("The text is hidden while you retell it."));
			cover->setAlignment(Qt::AlignCenter);
			cover->setFrameShape(QFrame::StyledPanel);
			cover->setEnabled(false);
			m_textPages = new QStackedWidget;
			m_textPages->addWidget(m_text);
			m_textPages->addWidget(cover);
			m_hideText = new QCheckBox(tr("Hide the text while I retell"));
			m_hideText->setChecked(true);
			QHBoxLayout* textHeader = new QHBoxLayout;
			textHeader->addWidget(new QLabel(tr("The text")));
			textHeader->addStretch(1);
			textHeader->addWidget(m_hideText);

			// -- the commands --
			m_listen = new QPushButton(tr("Listen"));
			m_record = new QPushButton(tr("Record"));
			m_playTake = new QPushButton(tr("My recording"));
			m_retry = new QPushButton(tr("Try again"));
			m_record->setMinimumWidth((std::max)(m_record->sizeHint().width(), 110));
			m_record->setFont(Scaled(m_record->font(), 1.0, true));
			m_listen->setToolTip(tr("Reads the text to you (%1)").arg(QKeySequence(Qt::CTRL | Qt::Key_L).toString(QKeySequence::NativeText)));
			m_record->setToolTip(tr("Space or %1").arg(QKeySequence(Qt::CTRL | Qt::Key_R).toString(QKeySequence::NativeText)));
			m_playTake->setToolTip(QKeySequence(Qt::CTRL | Qt::Key_P).toString(QKeySequence::NativeText));
			QHBoxLayout* commands = new QHBoxLayout;
			commands->addWidget(m_listen);
			commands->addSpacing(12);
			commands->addWidget(m_record);
			commands->addWidget(m_playTake);
			commands->addStretch(1);
			m_check = new QComboBox;
			m_check->addItem(tr("Key words"), int(ERetellingCheck::KeyWords));
			m_check->addItem(tr("Language model"), int(ERetellingCheck::LanguageModel));
			m_check->setToolTip(tr("Key words: which key words of the text you said. Fast.\n"
				"Language model: also written feedback - what you left out, what you changed, and your language. "
				"It understands other words for the same thing, but takes longer and needs a large model."));
			commands->addWidget(new QLabel(tr("Check with")));
			commands->addWidget(m_check);
			commands->addWidget(m_retry);

			m_level = new QProgressBar;
			m_level->setRange(0, 100);
			m_level->setTextVisible(false);
			m_level->setFixedHeight(10);
			m_activity = new QLabel;
			m_note = new QLabel;
			m_note->setWordWrap(true);

			// -- the result --
			m_score = new QLabel;
			m_score->setFont(Scaled(m_score->font(), 2.6, true));
			m_verdict = new QLabel;
			m_verdict->setFont(Scaled(m_verdict->font(), 1.3, true));
			m_stats = new QLabel;
			m_stats->setWordWrap(true);
			QVBoxLayout* verdictColumn = new QVBoxLayout;
			verdictColumn->addWidget(m_verdict);
			verdictColumn->addWidget(m_stats);
			QHBoxLayout* result = new QHBoxLayout;
			result->addWidget(m_score, 0, Qt::AlignTop);
			result->addSpacing(12);
			result->addLayout(verdictColumn, 1);
			m_details = new QTextBrowser;
			m_details->setOpenLinks(false);
			m_details->setPlaceholderText(tr("After a retelling: what was heard, and the text sentence by sentence - told, partly told or missed."));

			QVBoxLayout* layout = new QVBoxLayout(this);
			layout->setContentsMargins(24, 16, 16, 16);
			layout->addWidget(heading);
			layout->addWidget(m_notice);
			layout->addLayout(textHeader);
			layout->addWidget(m_textPages, 2);
			layout->addLayout(commands);
			layout->addWidget(m_level);
			layout->addWidget(m_activity);
			layout->addWidget(m_note);
			layout->addLayout(result);
			layout->addWidget(m_details, 3);

			// a word-wrapped label asks for the width of its whole text: do not let one widen the window
			for (QLabel* label : { m_notice, m_activity, m_note, m_stats })
				label->setMinimumWidth(120);

			connect(m_listen, &QPushButton::clicked, this, &CRetellingView::OnListen);
			connect(m_record, &QPushButton::clicked, this, &CRetellingView::OnRecord);
			connect(m_playTake, &QPushButton::clicked, this, &CRetellingView::OnPlayTake);
			connect(m_retry, &QPushButton::clicked, this, &CRetellingView::OnRetry);
			connect(m_check, &QComboBox::activated, this, &CRetellingView::OnCheckChanged);

			// the keys work while the view is shown; Space still types a space in the text
			struct SKey { QKeySequence keys; void (CRetellingView::*slot)(); };
			const SKey keys[] = {
				{ QKeySequence(Qt::Key_Space), &CRetellingView::OnRecord },
				{ QKeySequence(Qt::CTRL | Qt::Key_R), &CRetellingView::OnRecord },
				{ QKeySequence(Qt::CTRL | Qt::Key_L), &CRetellingView::OnListen },
				{ QKeySequence(Qt::CTRL | Qt::Key_P), &CRetellingView::OnPlayTake },
			};
			for (const SKey& key : keys)
			{
				QShortcut* shortcut = new QShortcut(key.keys, this);
				shortcut->setContext(Qt::WindowShortcut);
				shortcut->setAutoRepeat(false);
				connect(shortcut, &QShortcut::activated, this, key.slot);
			}

			m_timer = new QTimer(this);
			connect(m_timer, &QTimer::timeout, this, &CRetellingView::OnTimer);
			m_timer->start(TimerMs);
			OnTimer();
		}

		CRetellingView::~CRetellingView() = default;

		// ---- open / close --------------------------------------------------------------------

		void CRetellingView::Open()
		{
			Close();
			try
			{
				m_retelling = m_core.OpenRetelling();
				m_openError.clear();
				if (m_text->toPlainText().trimmed().isEmpty())
					m_text->setPlainText(QString::fromStdString(m_retelling->GetText()));
				m_check->setCurrentIndex(m_check->findData(int(m_retelling->GetCheck())));
			}
			catch (const std::exception& exc)
			{
				m_openError = QString::fromUtf8(exc.what());
			}
			m_resultId = ~uint64_t(0);
			m_messageId = 0;
			ShowNote(QString(), false);
			OnTimer();
		}

		void CRetellingView::Close()
		{
			if (m_retelling)
				ApplyText();   // keep what was typed
			m_retelling.reset();
			OnTimer();
		}

		void CRetellingView::StopActivity()
		{
			if (m_retelling)
				m_retelling->Stop();
			OnTimer();
		}

		// ---- commands ------------------------------------------------------------------------

		void CRetellingView::ApplyText()
		{
			if (m_retelling)
				m_retelling->SetText(m_text->toPlainText().toStdString());
		}

		void CRetellingView::OnListen()
		{
			if (!m_retelling)
				return;
			ApplyText();
			ShowNote(QString(), false);
			if (m_text->toPlainText().trimmed().isEmpty())
			{
				ShowNote(tr("Paste a text first."), false);
				m_text->setFocus();
			}
			else
				m_retelling->Listen();
			OnTimer();
		}

		void CRetellingView::OnRecord()
		{
			if (!m_retelling)
				return;
			if (m_stopShown)
				m_retelling->Stop();
			else if (m_text->toPlainText().trimmed().isEmpty())
			{
				ShowNote(tr("Paste the text you are going to retell first."), false);
				m_text->setFocus();
			}
			else
			{
				ApplyText();
				ShowNote(QString(), false);
				m_retelling->Record();
			}
			OnTimer();
		}

		void CRetellingView::OnPlayTake()
		{
			if (m_retelling)
				m_retelling->PlayTake();
			OnTimer();
		}

		void CRetellingView::OnCheckChanged(int index)
		{
			if (!m_retelling || index < 0)
				return;
			try
			{
				m_retelling->SetCheck(ERetellingCheck(m_check->itemData(index).toInt()));
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
			}
			OnTimer();
		}

		void CRetellingView::OnRetry()
		{
			Open();
		}

		// ---- drawing -------------------------------------------------------------------------

		QString CRetellingView::Colour(ETone tone)
		{
			switch (tone)
			{
			case ETone::Good: return QStringLiteral("#2e7d32");
			case ETone::Warning: return QStringLiteral("#b26a00");
			case ETone::Bad: return QStringLiteral("#c62828");
			default: return QStringLiteral("#606060");
			}
		}

		void CRetellingView::ShowNote(const QString& text, bool problem)
		{
			m_note->setText(text);
			m_note->setStyleSheet(problem ? QStringLiteral("color: #c62828;") : QString());
		}

		void CRetellingView::OnTimer()
		{
			if (!m_retelling)
			{
				for (QPushButton* button : { m_listen, m_record, m_playTake })
					button->setEnabled(false);
				m_check->setEnabled(false);
				m_retry->setVisible(!m_openError.isEmpty());
				m_textPages->setCurrentIndex(0);
				m_level->setRange(0, 100);
				m_level->setValue(0);
				m_activity->setText(QString());
				if (!m_openError.isEmpty())
					ShowNote(m_openError, true);
				return;
			}
			m_retry->setVisible(false);
			try
			{
				ShowStatus(m_retelling->GetStatus());
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
			}
		}

		void CRetellingView::ShowStatus(const SRetellingStatus& status)
		{
			typedef SRetellingStatus::EState EState;

			// what is missing
			QString notice;
			for (const std::string& line : status.notices)
				notice += QString::fromStdString(line).toHtmlEscaped() + QStringLiteral("<br>");
			if (!notice.isEmpty())
				notice += tr("<a href=\"models\">Open Model settings</a> to install what is missing.");
			if (notice != m_notice->text())
			{
				m_notice->setText(notice);
				m_notice->setVisible(!notice.isEmpty());
			}

			// the commands
			const bool stop = status.state != EState::Idle;
			if (stop != m_stopShown)
			{
				m_stopShown = stop;
				m_record->setText(stop ? tr("Stop") : tr("Record"));
			}
			m_record->setEnabled(stop ? status.canStop : status.canRecord);
			m_listen->setEnabled(status.canListen);
			m_playTake->setEnabled(status.canPlayTake);
			m_check->setEnabled(true);
			const bool recording = status.state == EState::Recording;
			m_textPages->setCurrentIndex(recording && m_hideText->isChecked() ? 1 : 0);
			m_text->setReadOnly(stop);

			// what is happening
			QString activity;
			switch (status.state)
			{
			case EState::ReadingText: activity = tr("Reading the text to you..."); break;
			case EState::Recording:
				activity = status.speechHeard ? tr("Recording  %1 s  - press Stop when you have finished").arg(status.recordingSeconds, 0, 'f', 0)
					: tr("Recording  %1 s  - tell the text in your own words").arg(status.recordingSeconds, 0, 'f', 0);
				break;
			case EState::Judging:
				activity = status.stage.empty() ? tr("Working...") : tr("%1...").arg(QString::fromStdString(status.stage));
				if (status.steps > 1)
					activity = tr("Step %1 of %2: %3").arg(status.step).arg(status.steps).arg(activity);
				if (status.progress > 0.0)
					activity += tr("  %1%").arg(int(status.progress * 100.0));
				activity += tr("   %1 s").arg(int(status.stageSeconds));
				break;
			case EState::PlayingTake: activity = tr("Your recording..."); break;
			default: break;
			}
			if (activity != m_activity->text())
				m_activity->setText(activity);
			if (status.state == EState::Judging && status.progress <= 0.0)
				m_level->setRange(0, 0);   // busy, no amount known
			else
			{
				m_level->setRange(0, 100);
				m_level->setValue(recording ? int((std::min)(1.0f, status.level) * 100.0f)
					: status.state == EState::Judging ? int(status.progress * 100.0) : 0);
			}

			if (status.messageId != m_messageId)
			{
				m_messageId = status.messageId;
				ShowNote(QString::fromStdString(status.message), status.messageIsError);
			}
			if (status.resultId != m_resultId)
			{
				m_resultId = status.resultId;
				ShowResult();
			}
		}

		void CRetellingView::ShowResult()
		{
			const SRetellingResult result = m_resultId == 0 ? SRetellingResult() : m_retelling->GetResult();
			if (result.id == 0)
			{
				m_score->setText(QString());
				m_verdict->setText(QString());
				m_stats->setText(QString());
				m_details->clear();
				return;
			}
			const QString colour = Colour(result.tone);
			m_score->setStyleSheet(QStringLiteral("color: %1;").arg(colour));
			m_score->setText(tr("%1%").arg(result.score));
			m_verdict->setStyleSheet(QStringLiteral("color: %1;").arg(colour));
			m_verdict->setText(QString::fromStdString(result.verdict));

			QStringList stats;
			const unsigned sentences = result.covered + result.partly + result.missed;
			QString told = tr("%1 of %2 sentences told").arg(result.covered).arg(sentences);
			if (result.partly > 0)
				told += tr(", %1 partly").arg(result.partly);
			stats << told;
			stats << (result.wordsPerMinute > 0 ? tr("%1 words in %2 s (%3 a minute)").arg(result.wordsSpoken).arg(result.seconds, 0, 'f', 0).arg(result.wordsPerMinute)
				: tr("%1 words").arg(result.wordsSpoken));
			if (result.order == SRetellingResult::EOrder::InOrder)
				stats << tr("in the order of the text");
			else if (result.order == SRetellingResult::EOrder::Mixed)
				stats << tr("in another order than the text");
			stats << tr("%1% of your words are not from the text").arg(result.ownWordsPercent);
			if (result.feedbackScore >= 0)
				stats << tr("the language model's estimate: %1%").arg(result.feedbackScore);
			m_stats->setText(stats.join(QString::fromUtf8("  \xC2\xB7  ")));

			// the language model's feedback, what was heard, then the text sentence by sentence
			QString html;
			if (result.feedbackAsked)
			{
				html += tr("<p><b>Feedback from the language model</b></p>");
				if (!result.feedbackProblem.empty())
					html += tr("<p style=\"color:#c62828;\">There is no feedback: %1</p>").arg(QString::fromStdString(result.feedbackProblem).toHtmlEscaped());
				if (!result.feedbackSummary.empty())
					html += QStringLiteral("<p>%1</p>").arg(QString::fromStdString(result.feedbackSummary).toHtmlEscaped());
				const struct { QString title; const std::vector<std::string>* items; } sections[] = {
					{ tr("Left out"), &result.feedbackMissing },
					{ tr("Not as in the text"), &result.feedbackWrong },
					{ tr("Language"), &result.feedbackLanguage },
				};
				for (const auto& section : sections)
				{
					if (section.items->empty())
						continue;
					html += QStringLiteral("<p style=\"margin-bottom:0px;\"><i>%1</i></p><ul style=\"margin-top:2px;\">").arg(section.title);
					for (const std::string& item : *section.items)
						html += QStringLiteral("<li>%1</li>").arg(QString::fromStdString(item).toHtmlEscaped());
					html += QStringLiteral("</ul>");
				}
				if (result.feedbackProblem.empty())
					html += tr("<p style=\"color:#606060;\">A language model wrote this: it can be wrong. The score above counts key words.</p>");
			}
			html += tr("<p><b>What was heard</b></p><p>%1</p>").arg(QString::fromStdString(result.transcript).toHtmlEscaped());
			html += tr("<p><b>The text, sentence by sentence</b></p>");
			for (const SRetellingSentence& sentence : result.sentences)
			{
				const bool covered = sentence.state == SRetellingSentence::EState::Covered;
				const bool partly = sentence.state == SRetellingSentence::EState::Partly;
				const QString mark = covered ? tr("told") : partly ? tr("partly told") : tr("missed");
				QString line = QStringLiteral("<p style=\"margin-top:4px; margin-bottom:4px;\"><span style=\"color:%1;\"><b>%2</b> &nbsp;%3</span>")
					.arg(Colour(covered ? ETone::Good : partly ? ETone::Warning : ETone::Bad), mark, QString::fromStdString(sentence.text).toHtmlEscaped());
				if (!sentence.missedWords.empty() && sentence.state != SRetellingSentence::EState::Missed)
				{
					QStringList words;
					for (const std::string& word : sentence.missedWords)
						words << QString::fromStdString(word).toHtmlEscaped();
					line += tr("<br><span style=\"color:#606060;\">not heard: %1</span>").arg(words.join(QStringLiteral(", ")));
				}
				html += line + QStringLiteral("</p>");
			}
			m_details->setHtml(html);
		}
	}
}
