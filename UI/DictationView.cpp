#include "DictationView.h"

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
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <exception>

namespace LanguageTrainer
{
	namespace ui
	{
		namespace
		{
			QComboBox* PercentCombo(int from, int to)
			{
				QComboBox* combo = new QComboBox;
				for (int percent = from; percent <= to; percent += 10)
					combo->addItem(QStringLiteral("%1%").arg(percent), percent);
				return combo;
			}

			void SelectPercent(QComboBox* combo, double value, int fallback)
			{
				const int index = combo->findData(int(std::lround(value * 10.0)) * 10);
				combo->setCurrentIndex(index >= 0 ? index : combo->findData(fallback));
			}
		}

		CDictationView::CDictationView(IAppBridge& core, QWidget* parent)
			: QWidget(parent)
			, m_core(core)
		{
			QLabel* heading = new QLabel(tr("Dictation"));
			QFont headingFont = heading->font();
			headingFont.setPointSizeF(headingFont.pointSizeF() * 1.6);
			headingFont.setBold(true);
			heading->setFont(headingFont);

			m_notice = new QLabel;
			m_notice->setWordWrap(true);
			m_notice->setMinimumWidth(120);
			m_notice->setStyleSheet(QStringLiteral("QLabel { background: #fff4d6; color: #5c4400; border: 1px solid #e6c766; border-radius: 4px; padding: 6px; }"));
			m_notice->setVisible(false);
			connect(m_notice, &QLabel::linkActivated, this, [this](const QString&) { emit modelSettingsRequested(); });

			// -- the text, or a cover over it while it is dictated --
			m_text = new QPlainTextEdit;
			m_text->setPlaceholderText(tr("Paste the text here. Listen reads it to you; Dictation reads it slowly, part by part, so you can write it down."));
			m_text->setTabChangesFocus(true);
			QLabel* cover = new QLabel(tr("The text is hidden while it is dictated.\nPress Stop to see it."));
			cover->setAlignment(Qt::AlignCenter);
			cover->setFrameShape(QFrame::StyledPanel);
			cover->setEnabled(false);
			m_textPages = new QStackedWidget;
			m_textPages->addWidget(m_text);
			m_textPages->addWidget(cover);

			// -- the voice --
			m_voice = new QComboBox;
			m_voice->setMinimumWidth(200);
			m_speed = PercentCombo(70, 130);
			QHBoxLayout* voiceRow = new QHBoxLayout;
			voiceRow->addWidget(new QLabel(tr("Voice")));
			voiceRow->addWidget(m_voice);
			voiceRow->addSpacing(16);
			voiceRow->addWidget(new QLabel(tr("Speed")));
			voiceRow->addWidget(m_speed);
			voiceRow->addStretch(1);

			// -- the dictation --
			m_dictationSpeed = PercentCombo(50, 100);
			m_repeats = new QComboBox;
			m_repeats->addItem(tr("once"), 1);
			m_repeats->addItem(tr("twice"), 2);
			m_repeats->addItem(tr("3 times"), 3);
			m_repeats->addItem(tr("4 times"), 4);
			m_pause = new QComboBox;
			m_pause->addItem(tr("short"), int(SDictationSetup::EPause::Short));
			m_pause->addItem(tr("normal"), int(SDictationSetup::EPause::Normal));
			m_pause->addItem(tr("long"), int(SDictationSetup::EPause::Long));
			m_hideText = new QCheckBox(tr("Hide the text"));
			m_hideText->setChecked(true);
			m_hideText->setToolTip(tr("Covers the text while it is dictated."));
			QHBoxLayout* dictationRow = new QHBoxLayout;
			QLabel* dictationLabel = new QLabel(tr("Dictation:"));
			QFont bold = dictationLabel->font();
			bold.setBold(true);
			dictationLabel->setFont(bold);
			dictationRow->addWidget(dictationLabel);
			dictationRow->addWidget(new QLabel(tr("Speed")));
			dictationRow->addWidget(m_dictationSpeed);
			dictationRow->addSpacing(12);
			m_partWords = new QComboBox;
			for (int words = 2; words <= 6; ++words)
				m_partWords->addItem(tr("%1").arg(words), words);
			m_partWords->setToolTip(tr("How many words are said in one go, at most."));
			dictationRow->addWidget(new QLabel(tr("Words at a time")));
			dictationRow->addWidget(m_partWords);
			dictationRow->addSpacing(12);
			dictationRow->addWidget(new QLabel(tr("Pause to write")));
			dictationRow->addWidget(m_pause);
			dictationRow->addSpacing(12);
			dictationRow->addWidget(m_hideText);
			dictationRow->addStretch(1);

			// stricter ways
			m_wordPause = new QComboBox;
			m_wordPause->addItem(tr("none"), 0);
			for (int tenths : { 5, 10, 15, 20, 30 })
				m_wordPause->addItem(tr("%1 s").arg(tenths / 10.0), tenths);
			m_wordPause->setToolTip(tr("With \"none\" the words of a part are said together, as in speech. Otherwise every word is said by itself with this silence after it."));
			m_punctuation = new QCheckBox(tr("Say the punctuation marks"));
			m_punctuation->setToolTip(tr("Reads the marks by name: comma, full stop, question mark, open bracket, quotes."));
			QHBoxLayout* teacherRow = new QHBoxLayout;
			teacherRow->addSpacing(dictationLabel->sizeHint().width() + teacherRow->spacing());
			teacherRow->addWidget(new QLabel(tr("Say each part")));
			teacherRow->addWidget(m_repeats);
			teacherRow->addSpacing(12);
			teacherRow->addWidget(new QLabel(tr("Pause after each word")));
			teacherRow->addWidget(m_wordPause);
			teacherRow->addSpacing(12);
			teacherRow->addWidget(m_punctuation);
			teacherRow->addStretch(1);

			// -- the commands --
			m_listen = new QPushButton(tr("Listen"));
			m_dictate = new QPushButton(tr("Dictation"));
			m_stop = new QPushButton(tr("Stop"));
			m_retry = new QPushButton(tr("Try again"));
			for (QPushButton* button : { m_listen, m_dictate, m_stop })
				button->setMinimumWidth(110);
			m_listen->setToolTip(tr("Reads the text at the usual pace (%1)").arg(QKeySequence(Qt::CTRL | Qt::Key_L).toString(QKeySequence::NativeText)));
			m_dictate->setToolTip(tr("Reads the text slowly, part by part, with pauses to write (%1)").arg(QKeySequence(Qt::CTRL | Qt::Key_D).toString(QKeySequence::NativeText)));
			m_stop->setToolTip(tr("Esc"));
			QHBoxLayout* commands = new QHBoxLayout;
			commands->addWidget(m_listen);
			commands->addWidget(m_dictate);
			commands->addWidget(m_stop);
			commands->addStretch(1);
			commands->addWidget(m_retry);

			m_progress = new QProgressBar;
			m_progress->setTextVisible(false);
			m_progress->setFixedHeight(8);
			m_activity = new QLabel;
			m_activity->setMinimumWidth(120);
			m_note = new QLabel;
			m_note->setWordWrap(true);
			m_note->setMinimumWidth(120);

			QVBoxLayout* layout = new QVBoxLayout(this);
			layout->setContentsMargins(24, 16, 16, 16);
			layout->addWidget(heading);
			layout->addWidget(m_notice);
			layout->addWidget(new QLabel(tr("Your text")));
			layout->addWidget(m_textPages, 1);
			layout->addLayout(voiceRow);
			layout->addLayout(dictationRow);
			layout->addLayout(teacherRow);
			layout->addLayout(commands);
			layout->addWidget(m_progress);
			layout->addWidget(m_activity);
			layout->addWidget(m_note);

			connect(m_listen, &QPushButton::clicked, this, &CDictationView::OnListen);
			connect(m_dictate, &QPushButton::clicked, this, &CDictationView::OnDictate);
			connect(m_stop, &QPushButton::clicked, this, &CDictationView::OnStop);
			connect(m_retry, &QPushButton::clicked, this, &CDictationView::OnRetry);
			connect(m_voice, &QComboBox::activated, this, &CDictationView::OnVoiceChanged);
			for (QComboBox* combo : { m_speed, m_dictationSpeed, m_repeats, m_pause, m_wordPause, m_partWords })
				connect(combo, &QComboBox::activated, this, &CDictationView::OnSetupChanged);
			connect(m_punctuation, &QCheckBox::clicked, this, &CDictationView::OnSetupChanged);

			// the keys work while the view is shown
			struct SKey { QKeySequence keys; void (CDictationView::*slot)(); };
			const SKey keys[] = {
				{ QKeySequence(Qt::CTRL | Qt::Key_L), &CDictationView::OnListen },
				{ QKeySequence(Qt::CTRL | Qt::Key_D), &CDictationView::OnDictate },
				{ QKeySequence(Qt::Key_Escape), &CDictationView::OnStop },
			};
			for (const SKey& key : keys)
			{
				QShortcut* shortcut = new QShortcut(key.keys, this);
				shortcut->setContext(Qt::WindowShortcut);
				shortcut->setAutoRepeat(false);
				connect(shortcut, &QShortcut::activated, this, key.slot);
			}

			m_timer = new QTimer(this);
			connect(m_timer, &QTimer::timeout, this, &CDictationView::OnTimer);
			m_timer->start(TimerMs);
			OnTimer();
		}

		CDictationView::~CDictationView() = default;

		// ---- open / close --------------------------------------------------------------------

		void CDictationView::Open()
		{
			Close();
			try
			{
				m_dictation = m_core.OpenDictation();
				m_openError.clear();
				if (m_text->toPlainText().trimmed().isEmpty())
					m_text->setPlainText(QString::fromStdString(m_dictation->GetText()));
				ShowSetup();
			}
			catch (const std::exception& exc)
			{
				m_openError = QString::fromUtf8(exc.what());
			}
			ShowNote(QString(), false);
			OnTimer();
		}

		void CDictationView::Close()
		{
			m_dictation.reset();   // stops the reading
			m_voice->clear();
			m_wasReading = false;
			OnTimer();
		}

		void CDictationView::StopReading()
		{
			if (m_dictation)
				m_dictation->Stop();
			OnTimer();
		}

		// ---- the voice and the pace ----------------------------------------------------------

		void CDictationView::FillVoices()
		{
			const std::vector<SVoiceChoice> voices = m_dictation->GetVoices();
			const QString current = QString::fromStdString(m_dictation->GetVoiceId());
			for (const SVoiceChoice& voice : voices)
			{
				m_voice->addItem(QString::fromStdString(voice.name), QString::fromStdString(voice.id));
				if (QString::fromStdString(voice.id) == current)
					m_voice->setCurrentIndex(m_voice->count() - 1);
			}
		}

		void CDictationView::ShowSetup()
		{
			const SDictationSetup setup = m_dictation->GetSetup();
			SelectPercent(m_speed, setup.speed, 100);
			SelectPercent(m_dictationSpeed, setup.dictationSpeed, 70);
			const int repeats = m_repeats->findData(int(setup.repeats));
			m_repeats->setCurrentIndex(repeats >= 0 ? repeats : m_repeats->count() - 1);
			m_pause->setCurrentIndex(m_pause->findData(int(setup.pause)));
			const int words = m_partWords->findData(int(setup.partWords));
			m_partWords->setCurrentIndex(words >= 0 ? words : m_partWords->count() - 1);
			// the nearest step of the pause after a word
			int nearest = 0;
			for (int i = 1; i < m_wordPause->count(); ++i)
			{
				if (std::abs(m_wordPause->itemData(i).toInt() / 10.0 - setup.wordPause) < std::abs(m_wordPause->itemData(nearest).toInt() / 10.0 - setup.wordPause))
					nearest = i;
			}
			m_wordPause->setCurrentIndex(nearest);
			m_canSpeakPunctuation = setup.canSpeakPunctuation;
			m_punctuation->setChecked(setup.speakPunctuation && setup.canSpeakPunctuation);
			if (!setup.canSpeakPunctuation)
				m_punctuation->setToolTip(tr("The names of the punctuation marks are not known for this language yet."));
		}

		void CDictationView::OnVoiceChanged(int index)
		{
			if (!m_dictation || index < 0)
				return;
			try
			{
				m_dictation->SetVoice(m_voice->itemData(index).toString().toStdString());
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
			}
		}

		void CDictationView::OnSetupChanged()
		{
			if (!m_dictation)
				return;
			try
			{
				SDictationSetup setup = m_dictation->GetSetup();
				setup.speed = m_speed->currentData().toInt() / 100.0;
				setup.dictationSpeed = m_dictationSpeed->currentData().toInt() / 100.0;
				setup.repeats = unsigned(m_repeats->currentData().toInt());
				setup.pause = SDictationSetup::EPause(m_pause->currentData().toInt());
				setup.wordPause = m_wordPause->currentData().toInt() / 10.0;
				setup.partWords = unsigned(m_partWords->currentData().toInt());
				if (m_canSpeakPunctuation)
					setup.speakPunctuation = m_punctuation->isChecked();
				m_dictation->SetSetup(setup);
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
				ShowSetup();
			}
		}

		// ---- commands ------------------------------------------------------------------------

		void CDictationView::Start(bool dictate)
		{
			if (!m_dictation)
				return;
			const std::string text = m_text->toPlainText().toStdString();
			ShowNote(QString(), false);
			if (!(dictate ? m_dictation->Dictate(text) : m_dictation->Listen(text)))
			{
				ShowNote(tr("Paste a text first."), false);
				m_text->setFocus();
			}
			OnTimer();
		}

		void CDictationView::OnListen()
		{
			Start(false);
		}

		void CDictationView::OnDictate()
		{
			Start(true);
		}

		void CDictationView::OnStop()
		{
			StopReading();
		}

		void CDictationView::OnRetry()
		{
			Open();
		}

		// ---- drawing -------------------------------------------------------------------------

		void CDictationView::ShowNote(const QString& text, bool problem)
		{
			m_note->setText(text);
			m_note->setStyleSheet(problem ? QStringLiteral("color: #c62828;") : QString());
		}

		void CDictationView::OnTimer()
		{
			typedef SDictationStatus::EState EState;
			if (!m_dictation)
			{
				for (QWidget* widget : { static_cast<QWidget*>(m_listen), static_cast<QWidget*>(m_dictate), static_cast<QWidget*>(m_stop),
					static_cast<QWidget*>(m_voice), static_cast<QWidget*>(m_speed), static_cast<QWidget*>(m_dictationSpeed),
					static_cast<QWidget*>(m_repeats), static_cast<QWidget*>(m_pause), static_cast<QWidget*>(m_wordPause), static_cast<QWidget*>(m_partWords),
					static_cast<QWidget*>(m_punctuation) })
					widget->setEnabled(false);
				m_retry->setVisible(!m_openError.isEmpty());
				m_textPages->setCurrentIndex(0);
				m_progress->setRange(0, 1);
				m_progress->setValue(0);
				m_activity->setText(QString());
				if (!m_openError.isEmpty())
					ShowNote(m_openError, true);
				return;
			}
			m_retry->setVisible(false);
			SDictationStatus status;
			try
			{
				status = m_dictation->GetStatus();
				if (m_voice->count() == 0 && status.notices.empty())
					FillVoices();
			}
			catch (const std::exception& exc)
			{
				ShowNote(QString::fromUtf8(exc.what()), true);
				return;
			}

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

			const bool reading = status.state != EState::Idle;
			m_listen->setEnabled(true);
			m_dictate->setEnabled(true);
			m_stop->setEnabled(reading);
			// the pace is taken when a reading starts
			for (QComboBox* combo : { m_speed, m_dictationSpeed, m_repeats, m_pause, m_wordPause, m_partWords })
				combo->setEnabled(!reading);
			m_punctuation->setEnabled(!reading && m_canSpeakPunctuation);
			m_voice->setEnabled(!reading && m_voice->count() > 0);
			m_textPages->setCurrentIndex(reading && status.dictating && m_hideText->isChecked() ? 1 : 0);
			m_text->setReadOnly(reading);

			// where the reading is
			QString activity;
			if (reading)
			{
				const QString where = status.sentence == 0 ? QString()
					: tr("sentence %1 of %2").arg(status.sentence).arg(status.sentenceCount);
				if (status.state == EState::Preparing)
					activity = status.sentence == 0 ? tr("Preparing the voice...") : tr("Preparing...  %1").arg(where);
				else if (!status.dictating)
					activity = tr("Reading: %1").arg(where);
				else
				{
					QString part;
					if (status.part == 0)
						part = tr("the whole sentence");
					else
					{
						part = status.partCount > 1 ? tr("part %1 of %2").arg(status.part).arg(status.partCount) : tr("the sentence");
						if (status.repeats > 1)
							part += tr(", time %1 of %2").arg(status.repeat).arg(status.repeats);
					}
					activity = tr("%1: %2, %3").arg(status.state == EState::Pausing ? tr("Write") : tr("Listen"), where, part);
				}
				m_progress->setRange(0, int(status.sentenceCount));
				m_progress->setValue(status.sentence > 0 ? int(status.sentence) - 1 : 0);
			}
			else if (m_wasReading)
			{
				// a reading ended
				if (!status.error.empty())
					ShowNote(QString::fromStdString(status.error), true);
				else if (status.finished)
				{
					activity = status.dictating ? tr("The dictation is finished. Compare what you wrote with the text.") : tr("The end of the text.");
					m_progress->setRange(0, 1);
					m_progress->setValue(1);
				}
				else
				{
					m_progress->setRange(0, 1);
					m_progress->setValue(0);
				}
			}
			else
				activity = m_activity->text();   // what the last reading left
			m_wasReading = reading;
			if (activity != m_activity->text())
				m_activity->setText(activity);
		}
	}
}
