#include "MainWindow.h"

#include "CoreBridge.h"
#include "DeviceSettingsDialog.h"
#include "DictationView.h"
#include "ListenRepeatView.h"
#include "ModelSettingsDialog.h"
#include "RetellingView.h"

#include <QComboBox>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QVBoxLayout>

namespace LanguageTrainer
{
	namespace ui
	{
		CMainWindow::CMainWindow(IAppBridge& core, QWidget* parent)
			: QMainWindow(parent)
			, m_core(core)
		{
			setWindowTitle(tr("LanguageTrainer"));
			resize(1100, 760);

			m_navigation = new QListWidget;
			m_navigation->setFixedWidth(190);
			m_navigation->setSpacing(2);
			m_views = new QStackedWidget;

			m_practice = new CListenRepeatView(m_core);
			connect(m_practice, &CListenRepeatView::modelSettingsRequested, this, &CMainWindow::OnModelSettings);
			m_navigation->addItem(tr("Listen, Repeat"));
			m_views->addWidget(m_practice);
			m_retelling = new CRetellingView(m_core);
			connect(m_retelling, &CRetellingView::modelSettingsRequested, this, &CMainWindow::OnModelSettings);
			m_navigation->addItem(tr("Retelling"));
			m_views->addWidget(m_retelling);
			AddView(tr("Grammar"), tr("Spoken grammar exercises."));
			AddView(tr("Error correction"), tr("Say the corrected version of a sentence with a mistake."));
			m_dictation = new CDictationView(m_core);
			connect(m_dictation, &CDictationView::modelSettingsRequested, this, &CMainWindow::OnModelSettings);
			m_navigation->addItem(tr("Dictation"));
			m_views->addWidget(m_dictation);
			AddView(tr("Progress"), tr("Your history and results over time."));

			connect(m_navigation, &QListWidget::currentRowChanged, this, &CMainWindow::OnViewChanged);
			m_navigation->setCurrentRow(0);

			QHBoxLayout* body = new QHBoxLayout;
			body->setContentsMargins(0, 0, 0, 0);
			body->addWidget(m_navigation);
			body->addWidget(m_views, 1);

			QWidget* central = new QWidget;
			QVBoxLayout* layout = new QVBoxLayout(central);
			layout->addWidget(CreateTopBar());
			layout->addLayout(body, 1);
			setCentralWidget(central);

			m_devices = new QLabel(QString::fromStdString(m_core.DescribeDevices()));
			statusBar()->addPermanentWidget(m_devices);
			const QString notice = QString::fromStdString(m_core.GetStartupNotice());
			if (!notice.isEmpty())
				statusBar()->showMessage(notice, 20000);

			OpenExercises();
		}

		void CMainWindow::closeEvent(QCloseEvent* event)
		{
			CloseExercises();   // stops a recording or playback before the window goes
			QMainWindow::closeEvent(event);
		}

		QWidget* CMainWindow::CreateTopBar()
		{
			QWidget* bar = new QWidget;
			QHBoxLayout* layout = new QHBoxLayout(bar);
			layout->setContentsMargins(0, 0, 0, 0);

			QPushButton* settings = new QPushButton(tr("Device settings..."));
			connect(settings, &QPushButton::clicked, this, &CMainWindow::OnDeviceSettings);
			if (!m_core.HasAudio())
			{
				settings->setEnabled(false);
				settings->setToolTip(tr("Audio devices are not supported on this platform yet."));
			}
			layout->addWidget(settings);

			QPushButton* models = new QPushButton(tr("Model settings..."));
			connect(models, &QPushButton::clicked, this, &CMainWindow::OnModelSettings);
			layout->addWidget(models);
			layout->addSpacing(16);

			layout->addWidget(new QLabel(tr("Language:")));
			m_languages = new QComboBox;
			const QString current = QString::fromStdString(m_core.GetLanguageId());
			for (const SLanguageChoice& language : m_core.GetLanguages())
			{
				m_languages->addItem(QString::fromStdString(language.displayName), QString::fromStdString(language.id));
				if (QString::fromStdString(language.id) == current)
					m_languages->setCurrentIndex(m_languages->count() - 1);
			}
			connect(m_languages, &QComboBox::currentIndexChanged, this, &CMainWindow::OnLanguageChanged);
			layout->addWidget(m_languages);
			layout->addStretch(1);
			return bar;
		}

		// A navigation entry with its (placeholder) view.
		void CMainWindow::AddView(const QString& title, const QString& description)
		{
			m_navigation->addItem(title);

			QWidget* view = new QWidget;
			QVBoxLayout* layout = new QVBoxLayout(view);
			layout->setContentsMargins(24, 16, 24, 16);

			QLabel* heading = new QLabel(title);
			QFont font = heading->font();
			font.setPointSizeF(font.pointSizeF() * 1.6);
			font.setBold(true);
			heading->setFont(font);
			layout->addWidget(heading);

			QLabel* text = new QLabel(description);
			text->setWordWrap(true);
			layout->addWidget(text);

			QLabel* note = new QLabel(tr("Not built yet."));
			note->setEnabled(false);
			layout->addWidget(note);
			layout->addStretch(1);

			m_views->addWidget(view);
		}

		// The exercises hold the microphone and the speaker, and the language and models they
		// were started with: they are closed around the settings dialogs and a language change.
		void CMainWindow::CloseExercises()
		{
			m_practice->Close();
			m_retelling->Close();
			m_dictation->Close();
		}

		void CMainWindow::OpenExercises()
		{
			m_practice->Open();
			m_retelling->Open();
			m_dictation->Open();
		}

		// The exercises share the speaker: the one that is left falls silent.
		void CMainWindow::OnViewChanged(int index)
		{
			m_practice->StopActivity();
			m_retelling->StopActivity();
			m_dictation->StopReading();
			m_views->setCurrentIndex(index);
		}

		void CMainWindow::OnDeviceSettings()
		{
			CloseExercises();
			try
			{
				CDeviceSettingsDialog dialog(m_core.OpenDeviceSettings(), this);
				dialog.exec();
			}
			catch (const std::exception& exc)
			{
				QMessageBox::warning(this, tr("Device settings"), QString::fromUtf8(exc.what()));
			}
			m_devices->setText(QString::fromStdString(m_core.DescribeDevices()));
			OpenExercises();
		}

		void CMainWindow::OnModelSettings()
		{
			CloseExercises();
			try
			{
				CModelSettingsDialog dialog(m_core.OpenModelSettings(), this);
				dialog.exec();
			}
			catch (const std::exception& exc)
			{
				QMessageBox::warning(this, tr("Model settings"), QString::fromUtf8(exc.what()));
			}
			OpenExercises();
		}

		void CMainWindow::OnLanguageChanged(int index)
		{
			CloseExercises();
			try
			{
				m_core.SetLanguage(m_languages->itemData(index).toString().toStdString());
				statusBar()->showMessage(tr("Language: %1").arg(m_languages->itemText(index)), 3000);
			}
			catch (const std::exception& exc)
			{
				QMessageBox::warning(this, tr("Language"), QString::fromUtf8(exc.what()));
			}
			OpenExercises();
		}
	}
}
