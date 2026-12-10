#include "ListenRepeatView.h"

#include <QComboBox>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QTextBrowser>
#include <QTimer>
#include <QToolTip>
#include <QCursor>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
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

		CListenRepeatView::CListenRepeatView(IAppBridge& core, QWidget* parent)
			: QWidget(parent)
			, m_core(core)
		{
			QLabel* heading = new QLabel(tr("Listen, Repeat"));
			heading->setFont(Scaled(heading->font(), 1.6, true));

			m_notice = new QLabel;
			m_notice->setWordWrap(true);
			m_notice->setStyleSheet(QStringLiteral("QLabel { background: #fff4d6; color: #5c4400; border: 1px solid #e6c766; border-radius: 4px; padding: 6px; }"));
			m_notice->setVisible(false);
			connect(m_notice, &QLabel::linkActivated, this, [this](const QString&) { emit modelSettingsRequested(); });

			// -- the text --
			m_text = new QPlainTextEdit;
			m_text->setPlaceholderText(tr("Paste the text you want to practise here. It is read to you sentence by sentence."));
			m_text->setTabChangesFocus(true);
			m_text->setMinimumHeight(fontMetrics().lineSpacing() * 3);
			m_text->setMaximumHeight(fontMetrics().lineSpacing() * 5);   // the room goes to the result

			// -- the voice --
			m_voice = new QComboBox;
			m_voice->setMinimumWidth(200);
			m_speed = new QComboBox;
			for (int percent = 70; percent <= 140; percent += 10)
				m_speed->addItem(percent == 100 ? tr("100% (normal)") : tr("%1%").arg(percent), percent);
			m_speed->setCurrentIndex(m_speed->findData(100));
			QHBoxLayout* voiceRow = new QHBoxLayout;
			voiceRow->addWidget(new QLabel(tr("Voice")));
			voiceRow->addWidget(m_voice);
			voiceRow->addSpacing(16);
			voiceRow->addWidget(new QLabel(tr("Speed")));
			voiceRow->addWidget(m_speed);
			voiceRow->addStretch(1);
			// What is happening ("Recording 2.1 s") is shown here, at the right of this row: a line
			// of its own would either stand empty or push the result down each time it appears.
			m_activity = new QLabel;
			m_activity->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
			voiceRow->addWidget(m_activity);

			// -- the phrase --
			QFrame* card = new QFrame;
			card->setFrameShape(QFrame::StyledPanel);
			QVBoxLayout* cardLayout = new QVBoxLayout(card);
			m_phrase = new QLabel;
			m_phrase->setWordWrap(true);
			m_phrase->setFont(Scaled(m_phrase->font(), 1.5, false));
			m_phrase->setTextInteractionFlags(Qt::TextSelectableByMouse);
			m_phrase->setMinimumHeight(m_phrase->fontMetrics().lineSpacing() * 2);
			m_phrase->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
			m_words = new QLabel;
			m_words->setWordWrap(true);
			m_words->setTextFormat(Qt::RichText);
			m_words->setFont(Scaled(m_words->font(), 1.15, false));
			connect(m_words, &QLabel::linkActivated, this, &CListenRepeatView::OnWordClicked);
			connect(m_words, &QLabel::linkHovered, this, &CListenRepeatView::OnWordHovered);
			cardLayout->addWidget(m_phrase);
			cardLayout->addWidget(m_words);
			// a grey panel, not a white one: it shows the phrase, nothing is typed into it
			card->setObjectName(QStringLiteral("phraseCard"));
			card->setStyleSheet(QStringLiteral("QFrame#phraseCard { background: #e4e4e4; border: 1px solid #c4c4c4; border-radius: 4px; }"));

			// -- the commands --
			m_listen = new QPushButton(tr("Listen"));
			m_slowly = new QPushButton(tr("Slowly"));
			m_record = new QPushButton(tr("Record"));
			m_playTake = new QPushButton(tr("Play my recording"));
			m_next = new QPushButton(tr("Next phrase"));
			m_retry = new QPushButton(tr("Try again"));
			// "Record" and "Stop", "Start" and "Next phrase" share a button: one width
			m_record->setMinimumWidth((std::max)(m_record->sizeHint().width(), 110));
			m_next->setMinimumWidth((std::max)(m_next->sizeHint().width(), 120));
			m_retry->setMinimumWidth(m_next->minimumWidth());
			m_record->setFont(Scaled(m_record->font(), 1.0, true));
			QHBoxLayout* commands = new QHBoxLayout;
			commands->addWidget(m_listen);
			commands->addWidget(m_slowly);
			commands->addSpacing(12);
			commands->addWidget(m_record);
			commands->addWidget(m_playTake);
			commands->addStretch(1);
			commands->addWidget(m_retry);
			commands->addWidget(m_next);

			m_level = new QProgressBar;
			m_level->setRange(0, 100);
			m_level->setTextVisible(false);
			m_level->setFixedHeight(8);
			m_note = new QLabel;
			m_note->setWordWrap(true);

			// -- the result --
			m_mark = new QLabel;
			m_mark->setFont(Scaled(m_mark->font(), 2.6, true));
			m_mark->setMinimumWidth(m_mark->fontMetrics().horizontalAdvance(QStringLiteral("100")) + 8);
			m_verdict = new QLabel;
			m_verdict->setFont(Scaled(m_verdict->font(), 1.3, true));
			m_workOn = new QLabel;
			m_workOn->setWordWrap(true);
			m_workOn->setTextFormat(Qt::RichText);
			QVBoxLayout* verdictColumn = new QVBoxLayout;
			verdictColumn->addWidget(m_verdict);
			verdictColumn->addWidget(m_workOn);
			QHBoxLayout* result = new QHBoxLayout;
			result->addWidget(m_mark, 0, Qt::AlignTop);
			result->addSpacing(12);
			result->addLayout(verdictColumn, 1);
			// word by word; scrolls when the phrase is long
			m_details = new QTextBrowser;
			m_details->setOpenLinks(false);
			m_details->setPlaceholderText(tr("After a recording: each word with the sounds that were expected and the sounds that were heard."));
			m_details->setMinimumHeight(fontMetrics().lineSpacing() * 5);
			connect(m_details, &QTextBrowser::anchorClicked, this, &CListenRepeatView::OnDetailsLink);

			QVBoxLayout* left = new QVBoxLayout;
			left->setSpacing(8);   // (a nested layout would take the 20 between the two columns)
			left->addWidget(heading);
			left->addWidget(m_notice);
			left->addWidget(new QLabel(tr("Your text")));
			left->addWidget(m_text);
			left->addLayout(voiceRow);
			left->addWidget(card);
			left->addLayout(commands);
			left->addWidget(m_level);
			left->addWidget(m_note);
			left->addLayout(result);
			left->addWidget(m_details, 1);

			// -- the session --
			QLabel* sessionHeading = new QLabel(tr("This session"));
			sessionHeading->setFont(Scaled(sessionHeading->font(), 1.0, true));
			m_stats = new QLabel;
			m_stats->setWordWrap(true);
			m_history = new QListWidget;
			m_history->setWordWrap(true);
			m_history->setToolTip(tr("Double-click a phrase to practise it again."));
			connect(m_history, &QListWidget::itemActivated, this, &CListenRepeatView::OnHistoryActivated);
			QVBoxLayout* right = new QVBoxLayout;
			right->setSpacing(6);
			right->addWidget(sessionHeading);
			right->addWidget(m_stats);
			right->addWidget(m_history, 1);
			QWidget* side = new QWidget;
			side->setLayout(right);
			side->setFixedWidth(250);
			right->setContentsMargins(0, 0, 0, 0);

			QHBoxLayout* layout = new QHBoxLayout(this);
			layout->setContentsMargins(24, 16, 16, 16);
			layout->setSpacing(20);
			layout->addLayout(left, 1);
			layout->addWidget(side);

			connect(m_listen, &QPushButton::clicked, this, &CListenRepeatView::OnListen);
			connect(m_slowly, &QPushButton::clicked, this, &CListenRepeatView::OnSlowly);
			connect(m_record, &QPushButton::clicked, this, &CListenRepeatView::OnRecord);
			connect(m_playTake, &QPushButton::clicked, this, &CListenRepeatView::OnPlayTake);
			connect(m_next, &QPushButton::clicked, this, &CListenRepeatView::OnNext);
			connect(m_retry, &QPushButton::clicked, this, &CListenRepeatView::OnRetry);
			connect(m_voice, &QComboBox::activated, this, &CListenRepeatView::OnVoiceChanged);
			connect(m_speed, &QComboBox::activated, this, &CListenRepeatView::OnSpeedChanged);

			// -- the keys: they work while the view is shown, wherever the focus is. Space
			// still types a space in the text (an editor claims the keys it types) --
			struct SKey { QKeySequence keys; void (CListenRepeatView::*slot)(); QPushButton* button; };
			const SKey keys[] = {
				{ QKeySequence(Qt::Key_Space), &CListenRepeatView::OnRecord, nullptr },
				{ QKeySequence(Qt::CTRL | Qt::Key_R), &CListenRepeatView::OnRecord, m_record },
				{ QKeySequence(Qt::CTRL | Qt::Key_L), &CListenRepeatView::OnListen, m_listen },
				{ QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L), &CListenRepeatView::OnSlowly, m_slowly },
				{ QKeySequence(Qt::CTRL | Qt::Key_P), &CListenRepeatView::OnPlayTake, m_playTake },
				{ QKeySequence(Qt::CTRL | Qt::Key_N), &CListenRepeatView::OnNext, m_next },
			};
			for (const SKey& key : keys)
			{
				QShortcut* shortcut = new QShortcut(key.keys, this);
				shortcut->setContext(Qt::WindowShortcut);
				shortcut->setAutoRepeat(false);
				connect(shortcut, &QShortcut::activated, this, key.slot);
				if (key.button == m_record)
					key.button->setToolTip(tr("Space or %1").arg(key.keys.toString(QKeySequence::NativeText)));
				else if (key.button != nullptr)
					key.button->setToolTip(key.keys.toString(QKeySequence::NativeText));
			}

			// a word-wrapped label asks for the width of its whole text: do not let one widen the window
			for (QLabel* label : { m_notice, m_phrase, m_words, m_activity, m_note, m_workOn, m_stats })
				label->setMinimumWidth(120);

			m_timer = new QTimer(this);
			connect(m_timer, &QTimer::timeout, this, &CListenRepeatView::OnTimer);
			m_timer->start(TimerMs);
			OnTimer();
		}

		CListenRepeatView::~CListenRepeatView() = default;

		// ---- open / close --------------------------------------------------------------------

		void CListenRepeatView::Open()
		{
			Close();
			try
			{
				m_session = m_core.OpenPractice();
				m_openError.clear();
				// the saved text, unless the user already typed one
				if (m_text->toPlainText().trimmed().isEmpty())
					m_text->setPlainText(QString::fromStdString(m_session->GetText()));
				ShowSpeed();
			}
			catch (const std::exception& exc)
			{
				m_openError = QString::fromUtf8(exc.what());
			}
			m_phraseId = m_resultId = m_historyRevision = ~uint64_t(0);
			m_messageId = 0;
			ShowNote(QString(), false);
			OnTimer();
		}

		void CListenRepeatView::Close()
		{
			if (m_session)
				ApplyText();   // keep what was typed
			m_session.reset();
			m_voice->clear();   // filled again when the voice model is loaded
			OnTimer();
		}

		void CListenRepeatView::StopActivity()
		{
			if (m_session)
				m_session->Stop();
			OnTimer();
		}

		// ---- the voice -----------------------------------------------------------------------

		void CListenRepeatView::FillVoices()
		{
			const std::vector<SVoiceChoice> voices = m_session->GetVoices();
			if (voices.empty())
				return;
			const QString current = QString::fromStdString(m_session->GetVoiceId());
			for (const SVoiceChoice& voice : voices)
			{
				m_voice->addItem(QString::fromStdString(voice.name), QString::fromStdString(voice.id));
				if (QString::fromStdString(voice.id) == current)
					m_voice->setCurrentIndex(m_voice->count() - 1);
			}
		}

		// Selects the saved speed (the nearest step).
		void CListenRepeatView::ShowSpeed()
		{
			const int percent = int(std::lround(m_session->GetSpeed() * 10.0)) * 10;
			const int index = m_speed->findData(percent);
			m_speed->setCurrentIndex(index >= 0 ? index : m_speed->findData(100));
		}

		void CListenRepeatView::OnVoiceChanged(int index)
		{
			if (!m_session || index < 0)
				return;
			try
			{
				m_session->SetVoice(m_voice->itemData(index).toString().toStdString());
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
			}
			OnTimer();
		}

		void CListenRepeatView::OnSpeedChanged(int index)
		{
			if (!m_session || index < 0)
				return;
			try
			{
				m_session->SetSpeed(m_speed->itemData(index).toInt() / 100.0);
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
			}
		}

		// ---- commands ------------------------------------------------------------------------

		// Gives the edited text to the exercise (it restarts from the first sentence).
		bool CListenRepeatView::ApplyText()
		{
			return m_session && m_session->SetText(m_text->toPlainText().toStdString());
		}

		void CListenRepeatView::OnNext()
		{
			if (!m_session)
				return;
			if (m_text->toPlainText().trimmed().isEmpty())
			{
				ShowNote(tr("Paste a text to practise first."), false);
				m_text->setFocus();
				return;
			}
			ShowNote(QString(), false);
			if (ApplyText())
				m_session->NextPhrase();
			OnTimer();
		}

		void CListenRepeatView::OnListen()
		{
			if (m_session)
				m_session->Listen(false);
			OnTimer();
		}

		void CListenRepeatView::OnSlowly()
		{
			if (m_session)
				m_session->Listen(true);
			OnTimer();
		}

		void CListenRepeatView::OnRecord()
		{
			if (!m_session)
				return;
			if (m_stopShown)
				m_session->Stop();
			else
			{
				ShowNote(QString(), false);
				m_session->Record();
			}
			OnTimer();
		}

		void CListenRepeatView::OnPlayTake()
		{
			if (m_session)
				m_session->PlayTake();
			OnTimer();
		}

		void CListenRepeatView::OnRetry()
		{
			if (m_session)
				m_session->Reload();
			else
				Open();
			OnTimer();
		}

		void CListenRepeatView::OnWordClicked(const QString& link)
		{
			if (m_session)
				m_session->SpeakWord(QUrl::fromPercentEncoding(link.toUtf8()).toStdString());
		}

		// In the word table: a word speaks it as it should sound, the arrow after what was heard
		// plays that word from the recording.
		void CListenRepeatView::OnDetailsLink(const QUrl& link)
		{
			if (!m_session)
				return;
			const QString target = link.toString();
			if (target.startsWith(QStringLiteral("own:")))
				m_session->PlayWord(size_t(target.mid(4).toUInt()));
			else if (target.startsWith(QStringLiteral("say:")))
				m_session->SpeakWord(QUrl::fromPercentEncoding(target.mid(4).toUtf8()).toStdString());
			OnTimer();
		}

		// Over a word: its phones, expected and heard.
		void CListenRepeatView::OnWordHovered(const QString& link)
		{
			const QString details = m_wordDetails.value(link);
			if (details.isEmpty())
				QToolTip::hideText();
			else
				QToolTip::showText(QCursor::pos(), details, m_words);
		}

		void CListenRepeatView::OnHistoryActivated(QListWidgetItem* item)
		{
			const QString phrase = item->data(Qt::UserRole).toString();
			if (m_session && !phrase.isEmpty())
				m_session->PracticePhrase(phrase.toStdString());
			OnTimer();
		}

		// ---- drawing -------------------------------------------------------------------------

		QString CListenRepeatView::Colour(ETone tone)
		{
			switch (tone)
			{
			case ETone::Good: return QStringLiteral("#2e7d32");
			case ETone::Warning: return QStringLiteral("#b26a00");
			case ETone::Bad: return QStringLiteral("#c62828");
			default: return QStringLiteral("#606060");
			}
		}

		void CListenRepeatView::ShowNote(const QString& text, bool problem)
		{
			m_note->setText(text);
			m_note->setStyleSheet(problem ? QStringLiteral("color: #c62828;") : QString());
			m_note->setVisible(!text.isEmpty());   // no empty line above the result
		}

		void CListenRepeatView::OnTimer()
		{
			if (!m_session)
			{
				// closed, or it could not be opened
				for (QPushButton* button : { m_listen, m_slowly, m_record, m_playTake, m_next })
					button->setEnabled(false);
				m_voice->setEnabled(false);
				m_speed->setEnabled(false);
				// "Try again" takes the place of "Next phrase" (never both: the row would widen the window)
				m_next->setVisible(false);
				m_retry->setVisible(!m_openError.isEmpty());
				m_next->setVisible(m_openError.isEmpty());
				m_level->setValue(0);
				m_activity->setText(QString());
				if (!m_openError.isEmpty())
					ShowNote(m_openError, true);
				return;
			}
			try
			{
				ShowStatus(m_session->GetStatus());
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
			}
		}

		void CListenRepeatView::ShowStatus(const SPracticeStatus& status)
		{
			typedef SPracticeStatus::EState EState;

			// what is missing
			QString notice;
			for (const std::string& line : status.notices)
				notice += QString::fromStdString(line).toHtmlEscaped() + QStringLiteral("<br>");
			if (!notice.isEmpty())
				notice += tr("<a href=\"models\">Open Model settings</a> to install it.");
			if (notice != m_notice->text())
			{
				m_notice->setText(notice);
				m_notice->setVisible(!notice.isEmpty());
			}

			// the voice: listed once its model is loaded
			if (m_voice->count() == 0 && status.speaking && status.state != EState::Loading && status.state != EState::Error)
				FillVoices();
			const bool quiet = status.state == EState::NoPhrase || status.state == EState::Ready;
			m_voice->setEnabled(m_voice->count() > 0 && quiet);
			m_speed->setEnabled(status.speaking);

			// the phrase
			if (status.phraseId != m_phraseId)
			{
				m_phraseId = status.phraseId;
				m_phrase->setText(status.phraseId == 0 ? tr("Paste your text above and press Start.") : QString::fromStdString(status.phrase));
				m_phrase->setEnabled(status.phraseId != 0);
			}

			// the commands
			const bool stop = status.state == EState::Recording || status.state == EState::PlayingPrompt || status.state == EState::PlayingTake;
			if (stop != m_stopShown)
			{
				m_stopShown = stop;
				m_record->setText(stop ? tr("Stop") : tr("Record"));
			}
			m_record->setEnabled(stop ? status.canStop : status.canRecord);
			m_listen->setEnabled(status.canListen);
			m_slowly->setEnabled(status.canListen);
			m_playTake->setEnabled(status.canPlayTake);
			m_next->setEnabled(status.canNext);
			const QString next = status.phraseId == 0 ? tr("Start") : tr("Next phrase");
			if (next != m_next->text())
				m_next->setText(next);
			if (status.state == EState::Error)
				m_next->setVisible(false);
			m_retry->setVisible(status.state == EState::Error);
			m_next->setVisible(status.state != EState::Error);

			// what is happening
			QString activity;
			switch (status.state)
			{
			case EState::Loading:
				activity = status.stage.empty() ? tr("Loading the models...")
					: tr("Loading: %1  %2%").arg(QString::fromStdString(status.stage)).arg(int(status.progress * 100.0));
				break;
			case EState::Preparing: activity = tr("Preparing the phrase..."); break;
			case EState::PlayingPrompt: activity = tr("Listen..."); break;
			case EState::Recording:
				activity = status.speechHeard ? tr("Recording  %1 s").arg(status.recordingSeconds, 0, 'f', 1)
					: tr("Recording  %1 s  - speak now").arg(status.recordingSeconds, 0, 'f', 1);
				break;
			case EState::PlayingTake: activity = tr("Your recording..."); break;
			case EState::Analyzing: activity = tr("Scoring..."); break;
			case EState::Error: activity = QString(); break;
			default: break;
			}
			if (activity != m_activity->text())
				m_activity->setText(activity);
			m_level->setValue(status.state == EState::Recording ? int((std::min)(1.0f, status.level) * 100.0f) : 0);

			// notices and errors
			if (status.state == EState::Error)
				ShowNote(QString::fromStdString(status.error), true);
			else if (status.messageId != m_messageId)
			{
				m_messageId = status.messageId;
				ShowNote(QString::fromStdString(status.message), false);
			}

			if (status.resultId != m_resultId)
			{
				m_resultId = status.resultId;
				ShowResult();
			}
			if (status.historyRevision != m_historyRevision)
			{
				m_historyRevision = status.historyRevision;
				ShowHistory();
			}

			QString stats;
			if (status.phrases == 0)
				stats = tr("No scored phrases yet.");
			else
				stats = tr("Phrases: %1\nAverage: %2 of %3").arg(status.phrases)
					.arg(status.average, 0, 'f', status.maximum <= 5.0 ? 2 : 0).arg(status.maximum, 0, 'f', 0);
			if (stats != m_stats->text())
				m_stats->setText(stats);
		}

		void CListenRepeatView::ShowResult()
		{
			const SPracticeResult result = m_resultId == 0 ? SPracticeResult() : m_session->GetResult();
			if (result.id == 0)
			{
				m_mark->setText(QString());
				m_verdict->setText(QString());
				m_details->clear();
				m_workOn->setText(QString());
				m_words->setText(QString());
				m_wordDetails.clear();
				return;
			}
			if (!result.scored)
			{
				m_mark->setText(QString());
				m_verdict->setStyleSheet(QString());
				m_verdict->setText(tr("Recorded (not scored)"));
				m_details->clear();
				m_workOn->setText(QString());
				m_words->setText(QString());
				return;
			}
			const QString colour = Colour(result.tone);
			m_mark->setStyleSheet(QStringLiteral("color: %1;").arg(colour));
			m_mark->setText(QString::fromStdString(result.mark));
			m_verdict->setStyleSheet(QStringLiteral("color: %1;").arg(colour));
			m_verdict->setText(QString::fromStdString(result.verdict));

			// the words by colour; a click speaks one
			QString words;
			m_wordDetails.clear();
			for (const SPracticeWord& word : result.words)
			{
				const QString text = QString::fromStdString(word.word);
				const QString link = QString::fromUtf8(QUrl::toPercentEncoding(text));
				words += QStringLiteral("<a href=\"%1\" style=\"color:%2; text-decoration:none;\">%3</a> ")
					.arg(link, Colour(word.tone), text.toHtmlEscaped());
				m_wordDetails.insert(link, tr("Expected: %1\nHeard: %2\nClick to hear the word slowly.")
					.arg(QString::fromStdString(word.expected), word.heard.empty() ? tr("nothing") : QString::fromStdString(word.heard)));
			}
			m_words->setText(words);

			QString workOn;
			if (!result.workOn.empty())
			{
				QStringList phones;
				for (const SPracticeWorkOn& item : result.workOn)
				{
					const QString phone = QStringLiteral("<b>%1</b>").arg(QString::fromStdString(item.phone).toHtmlEscaped());
					phones << (item.exampleWord.empty() ? phone : tr("%1 as in %2").arg(phone, QString::fromStdString(item.exampleWord).toHtmlEscaped()));
				}
				workOn = tr("Work on: %1").arg(phones.join(QStringLiteral(", ")));
			}
			m_workOn->setText(workOn);

			// each word with its sounds: what was expected, what was heard
			QString table = QStringLiteral("<table cellspacing=\"0\" cellpadding=\"3\">"
				"<tr><th align=\"left\">%1&nbsp;&nbsp;&nbsp;</th><th align=\"left\">%2&nbsp;&nbsp;&nbsp;</th><th align=\"left\">%3</th></tr>")
				.arg(tr("Word"), tr("Expected"), tr("Heard"));
			bool anyOwn = false;
			size_t index = 0;
			for (const SPracticeWord& word : result.words)
			{
				const size_t row = index++;
				const QString heard = word.heard.empty() ? tr("(nothing)") : QString::fromStdString(word.heard).toHtmlEscaped();
				// the heard sounds in the word's colour when they differ from the expected ones
				const bool same = word.heard == word.expected;
				const QString text = QString::fromStdString(word.word);
				// the arrow: this word as it was said
				const QString own = word.canPlay
					? QStringLiteral("&nbsp;&nbsp;&nbsp;<a href=\"own:%1\" style=\"color:#2e7d32; text-decoration:none;\">%2</a>").arg(row).arg(QString::fromUtf8("\xE2\x96\xB6"))
					: QString();
				anyOwn = anyOwn || word.canPlay;
				// the arrow after the expected sounds: the word as it should sound
				const QString link = QString::fromUtf8(QUrl::toPercentEncoding(text));
				const QString model = QStringLiteral("&nbsp;&nbsp;&nbsp;<a href=\"say:%1\" style=\"color:#1565c0; text-decoration:none;\">%2</a>")
					.arg(link, QString::fromUtf8("\xE2\x96\xB6"));
				table += QStringLiteral("<tr><td><b><a href=\"say:%5\" style=\"color:%1; text-decoration:none;\">%2</a></b>&nbsp;&nbsp;&nbsp;</td>"
					"<td>%3%7&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;</td><td>%4%6</td></tr>")
					.arg(Colour(word.tone), text.toHtmlEscaped(), QString::fromStdString(word.expected).toHtmlEscaped(),
						same ? heard : QStringLiteral("<span style=\"color:%1;\">%2</span>").arg(Colour(word.tone == ETone::Good ? ETone::Neutral : word.tone), heard),
						link, own, model);
			}
			table += QStringLiteral("</table>");
			const QString arrow = QString::fromUtf8("\xE2\x96\xB6");
			table += anyOwn
				? tr("<p style=\"color:#606060;\"><span style=\"color:#1565c0;\">%1</span> after the expected sounds: the word as it should sound. "
					"<span style=\"color:#2e7d32;\">%1</span> after the heard sounds: the word as you said it.</p>").arg(arrow)
				: tr("<p style=\"color:#606060;\"><span style=\"color:#1565c0;\">%1</span> after the expected sounds: the word as it should sound.</p>").arg(arrow);
			if (result.words.empty())
				table = tr("<p>Expected: %1<br>Heard: %2</p>").arg(QString::fromStdString(result.expected).toHtmlEscaped(),
					QString::fromStdString(result.heard).toHtmlEscaped());
			m_details->setHtml(table);
		}

		void CListenRepeatView::ShowHistory()
		{
			m_history->clear();
			const std::vector<SPracticeHistoryRow> rows = m_session->GetHistory();
			// the newest first
			for (size_t i = rows.size(); i-- > 0;)
			{
				const SPracticeHistoryRow& row = rows[i];
				QString text;
				if (!row.note.empty())
					text = tr("%1\n%2").arg(QString::fromStdString(row.phrase), QString::fromStdString(row.note));
				else
				{
					const QString trend = row.trend == SPracticeHistoryRow::ETrend::Up ? QStringLiteral(" ▲")
						: row.trend == SPracticeHistoryRow::ETrend::Down ? QStringLiteral(" ▼")
						: row.trend == SPracticeHistoryRow::ETrend::Same ? QStringLiteral(" =") : QString();
					text = QStringLiteral("%1%2   %3").arg(row.mark.empty() ? QStringLiteral("-") : QString::fromStdString(row.mark), trend,
						QString::fromStdString(row.phrase));
				}
				QListWidgetItem* item = new QListWidgetItem(text);
				item->setData(Qt::UserRole, QString::fromStdString(row.phrase));
				item->setForeground(QColor(Colour(row.note.empty() ? row.tone : ETone::Neutral)));
				m_history->addItem(item);
			}
		}
	}
}
