#include "ModelSettingsDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <exception>

namespace LanguageTrainer
{
	namespace ui
	{
		namespace
		{
			enum EColumn { ColumnName, ColumnUsedFor, ColumnSize, ColumnStatus, ColumnCount };
		}

		CModelSettingsDialog::CModelSettingsDialog(std::unique_ptr<IModelSettings> settings, QWidget* parent)
			: QDialog(parent)
			, m_settings(std::move(settings))
		{
			setWindowTitle(tr("Model settings"));
			resize(760, 700);

			// -- the folder --
			m_root = new QLineEdit;
			m_browseRoot = new QPushButton(tr("Browse..."));
			m_defaultRoot = new QPushButton(tr("Default"));
			QHBoxLayout* rootRow = new QHBoxLayout;
			rootRow->addWidget(new QLabel(tr("Models folder")));
			rootRow->addWidget(m_root, 1);
			rootRow->addWidget(m_browseRoot);
			rootRow->addWidget(m_defaultRoot);

			// -- the catalogue --
			m_table = new QTableWidget(0, ColumnCount);
			m_table->setHorizontalHeaderLabels({ tr("Model"), tr("Used for"), tr("Download"), tr("Status") });
			m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
			m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
			m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
			m_table->verticalHeader()->setVisible(false);
			m_table->horizontalHeader()->setSectionResizeMode(ColumnName, QHeaderView::Stretch);
			m_table->horizontalHeader()->setSectionResizeMode(ColumnUsedFor, QHeaderView::ResizeToContents);
			m_table->horizontalHeader()->setSectionResizeMode(ColumnSize, QHeaderView::ResizeToContents);
			m_table->horizontalHeader()->setSectionResizeMode(ColumnStatus, QHeaderView::ResizeToContents);
			m_table->setMinimumHeight(120);

			m_details = new QLabel;
			m_details->setWordWrap(true);
			m_details->setTextInteractionFlags(Qt::TextSelectableByMouse);
			m_details->setMinimumHeight(fontMetrics().lineSpacing() * 2);
			m_details->setAlignment(Qt::AlignLeft | Qt::AlignTop);

			// -- installing --
			m_installSelected = new QPushButton(tr("Install selected"));
			m_installMissing = new QPushButton(tr("Install all needed"));
			m_installMissing->setToolTip(tr("Installs the models marked \"needed\" that are not installed yet. The others are optional: select one to install it."));
			m_stop = new QPushButton(tr("Stop"));
			m_refresh = new QPushButton(tr("Refresh"));
			QHBoxLayout* installRow = new QHBoxLayout;
			installRow->addWidget(m_installSelected);
			installRow->addWidget(m_installMissing);
			installRow->addWidget(m_stop);
			installRow->addStretch(1);
			installRow->addWidget(m_refresh);

			m_progress = new QProgressBar;
			m_progress->setRange(0, 1000);
			m_progress->setTextVisible(false);
			m_stage = new QLabel;
			m_log = new QPlainTextEdit;
			m_log->setReadOnly(true);
			m_log->setMaximumBlockCount(500);
			m_log->setMinimumHeight(fontMetrics().lineSpacing() * 5);
			m_message = new QLabel;
			m_message->setWordWrap(true);

			// -- advanced --
			m_advanced = new QGroupBox(tr("Advanced"));
			QFormLayout* advanced = new QFormLayout(m_advanced);
			m_threads = new QSpinBox;
			m_threads->setRange(0, 256);
			m_threads->setSpecialValueText(tr("Automatic"));
			advanced->addRow(tr("Model threads"), m_threads);
			m_gpu = new QCheckBox(tr("Run the language model and speech to text on it"));
			m_gpu->setToolTip(tr("Much faster than the processor when the card has enough memory (about 4 GB for the language model). "
				"The pronunciation and voice models stay on the processor."));
			m_gpuName = new QLabel;
			m_gpuName->setWordWrap(true);
			m_gpuName->setMinimumWidth(120);
			QVBoxLayout* gpuColumn = new QVBoxLayout;
			gpuColumn->addWidget(m_gpu);
			gpuColumn->addWidget(m_gpuName);
			advanced->addRow(tr("Graphics card"), gpuColumn);
			m_python = new QLineEdit;
			m_python->setPlaceholderText(tr("Found automatically: tools/.venv-export, else python from PATH"));
			m_browsePython = new QPushButton(tr("Browse..."));
			QHBoxLayout* pythonRow = new QHBoxLayout;
			pythonRow->addWidget(m_python, 1);
			pythonRow->addWidget(m_browsePython);
			advanced->addRow(tr("Python for converting"), pythonRow);
			m_seed = new QLineEdit;
			m_seed->setPlaceholderText(tr("Optional: a folder that already holds a model's original files"));
			m_browseSeed = new QPushButton(tr("Browse..."));
			QHBoxLayout* seedRow = new QHBoxLayout;
			seedRow->addWidget(m_seed, 1);
			seedRow->addWidget(m_browseSeed);
			advanced->addRow(tr("Downloaded originals"), seedRow);

			QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close);

			QVBoxLayout* layout = new QVBoxLayout(this);
			layout->addLayout(rootRow);
			layout->addWidget(m_table, 2);
			layout->addWidget(m_details);
			layout->addLayout(installRow);
			layout->addWidget(m_progress);
			layout->addWidget(m_stage);
			layout->addWidget(m_log, 1);
			layout->addWidget(m_message);
			layout->addWidget(m_advanced);
			layout->addWidget(buttons);

			connect(m_root, &QLineEdit::editingFinished, this, &CModelSettingsDialog::OnSetupEdited);
			connect(m_python, &QLineEdit::editingFinished, this, &CModelSettingsDialog::OnSetupEdited);
			connect(m_seed, &QLineEdit::editingFinished, this, &CModelSettingsDialog::OnSetupEdited);
			connect(m_threads, &QSpinBox::editingFinished, this, &CModelSettingsDialog::OnSetupEdited);
			connect(m_gpu, &QCheckBox::clicked, this, &CModelSettingsDialog::OnSetupEdited);
			connect(m_browseRoot, &QPushButton::clicked, this, &CModelSettingsDialog::OnBrowseRoot);
			connect(m_defaultRoot, &QPushButton::clicked, this, &CModelSettingsDialog::OnDefaultRoot);
			connect(m_browsePython, &QPushButton::clicked, this, &CModelSettingsDialog::OnBrowsePython);
			connect(m_browseSeed, &QPushButton::clicked, this, &CModelSettingsDialog::OnBrowseSeed);
			connect(m_installSelected, &QPushButton::clicked, this, &CModelSettingsDialog::OnInstallSelected);
			connect(m_installMissing, &QPushButton::clicked, this, &CModelSettingsDialog::OnInstallMissing);
			connect(m_stop, &QPushButton::clicked, this, &CModelSettingsDialog::OnStop);
			connect(m_refresh, &QPushButton::clicked, this, &CModelSettingsDialog::OnRefresh);
			connect(m_table, &QTableWidget::itemSelectionChanged, this, &CModelSettingsDialog::OnSelectionChanged);
			connect(buttons, &QDialogButtonBox::rejected, this, &CModelSettingsDialog::reject);
			// Enter in a field saves the field; it must not press a button
			for (QPushButton* button : findChildren<QPushButton*>())
			{
				button->setAutoDefault(false);
				button->setDefault(false);
			}

			ShowSetup();
			m_settings->Refresh();

			m_timer = new QTimer(this);
			connect(m_timer, &QTimer::timeout, this, &CModelSettingsDialog::OnTimer);
			m_timer->start(TimerMs);
			OnTimer();
		}

		CModelSettingsDialog::~CModelSettingsDialog() = default;

		// ---- the setup -----------------------------------------------------------------------

		void CModelSettingsDialog::ShowSetup()
		{
			m_setup = m_settings->GetSetup();
			m_showing = true;
			m_root->setText(QDir::toNativeSeparators(QString::fromStdString(m_setup.root)));
			m_threads->setValue(int(m_setup.threads));
			m_gpu->setChecked(m_setup.useGpu);
			m_gpuName->setText(m_setup.gpuName.empty()
				? tr("No graphics card can be used: this build has no GPU support (ggml with Vulkan), or the computer has no suitable card.")
				: QString::fromStdString(m_setup.gpuName));
			m_python->setText(QDir::toNativeSeparators(QString::fromStdString(m_setup.python)));
			m_seed->setText(QDir::toNativeSeparators(QString::fromStdString(m_setup.seedDir)));
			m_showing = false;
		}

		// Saves the fields when they differ from what is saved, then reads the models again.
		void CModelSettingsDialog::ApplySetup()
		{
			if (m_showing)
				return;
			SModelSetup setup = m_setup;
			setup.root = QDir::fromNativeSeparators(m_root->text().trimmed()).toStdString();
			if (setup.root.empty())
				setup.root = m_setup.defaultRoot;
			setup.threads = unsigned(m_threads->value());
			setup.useGpu = m_gpu->isChecked();
			setup.python = QDir::fromNativeSeparators(m_python->text().trimmed()).toStdString();
			setup.seedDir = QDir::fromNativeSeparators(m_seed->text().trimmed()).toStdString();
			const bool same = QDir::fromNativeSeparators(QString::fromStdString(m_setup.root)).toStdString() == setup.root
				&& setup.threads == m_setup.threads
				&& setup.useGpu == m_setup.useGpu
				&& QDir::fromNativeSeparators(QString::fromStdString(m_setup.python)).toStdString() == setup.python
				&& QDir::fromNativeSeparators(QString::fromStdString(m_setup.seedDir)).toStdString() == setup.seedDir;
			if (same)
				return;
			try
			{
				m_settings->ApplySetup(setup);
				ShowMessage(QString(), false);
			}
			catch (const std::exception& exc)
			{
				ShowMessage(tr("The settings were not saved: %1").arg(QString::fromUtf8(exc.what())), true);
			}
			ShowSetup();   // what is saved now
			m_settings->Refresh();
			OnTimer();
		}

		void CModelSettingsDialog::OnSetupEdited()
		{
			ApplySetup();
		}

		void CModelSettingsDialog::OnBrowseRoot()
		{
			const QString folder = QFileDialog::getExistingDirectory(this, tr("Models folder"), m_root->text());
			if (folder.isEmpty())
				return;
			m_root->setText(QDir::toNativeSeparators(folder));
			ApplySetup();
		}

		void CModelSettingsDialog::OnDefaultRoot()
		{
			m_root->setText(QDir::toNativeSeparators(QString::fromStdString(m_setup.defaultRoot)));
			ApplySetup();
		}

		void CModelSettingsDialog::OnBrowsePython()
		{
#ifdef Q_OS_WIN
			const QString filter = tr("Python (python*.exe);;Programs (*.exe)");
#else
			const QString filter = tr("All files (*)");
#endif
			const QString file = QFileDialog::getOpenFileName(this, tr("Python for converting models"), m_python->text(), filter);
			if (file.isEmpty())
				return;
			m_python->setText(QDir::toNativeSeparators(file));
			ApplySetup();
		}

		void CModelSettingsDialog::OnBrowseSeed()
		{
			const QString folder = QFileDialog::getExistingDirectory(this, tr("Folder with downloaded original files"), m_seed->text());
			if (folder.isEmpty())
				return;
			m_seed->setText(QDir::toNativeSeparators(folder));
			ApplySetup();
		}

		// ---- the catalogue -------------------------------------------------------------------

		QString CModelSettingsDialog::Size(uint64_t bytes)
		{
			if (bytes == 0)
				return QString();
			const double megabytes = double(bytes) / (1024.0 * 1024.0);
			if (megabytes >= 1024.0)
				return tr("%1 GB").arg(megabytes / 1024.0, 0, 'f', 2);
			return tr("%1 MB").arg(megabytes, 0, 'f', megabytes < 10.0 ? 1 : 0);
		}

		void CModelSettingsDialog::FillTable(const SModelInstallStatus& status)
		{
			// keep the selection by model id
			QStringList selected;
			for (const QModelIndex& index : m_table->selectionModel()->selectedRows())
			{
				if (size_t(index.row()) < m_models.size())
					selected << QString::fromStdString(m_models[size_t(index.row())].id);
			}

			m_models = status.models;
			m_table->blockSignals(true);
			m_table->clearSelection();
			m_table->setRowCount(int(m_models.size()));
			for (int row = 0; row < int(m_models.size()); ++row)
			{
				const SModelChoice& model = m_models[size_t(row)];
				QString name = QString::fromStdString(model.name);
				if (model.needed)
					name = tr("%1  (needed)").arg(name);
				QString state;
				if (model.installed)
					state = tr("Installed");
				else if (model.install == SModelChoice::EInstall::Download)
					state = tr("Not installed");
				else if (model.install == SModelChoice::EInstall::Convert)
					state = tr("Not installed (converted with Python)");
				else
					state = tr("Cannot be installed now");

				const QString cells[ColumnCount] = { name, QString::fromStdString(model.usedFor),
					model.installed ? QString() : Size(model.sizeBytes), state };
				for (int column = 0; column < ColumnCount; ++column)
				{
					QTableWidgetItem* item = new QTableWidgetItem(cells[column]);
					if (column == ColumnSize)
						item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
					if (column == ColumnStatus && !model.installed && model.install == SModelChoice::EInstall::Unavailable)
						item->setForeground(QColor(0xC6, 0x28, 0x28));
					m_table->setItem(row, column, item);
				}
			}
			QAbstractItemView::SelectionMode mode = m_table->selectionMode();
			m_table->setSelectionMode(QAbstractItemView::MultiSelection);
			for (int row = 0; row < int(m_models.size()); ++row)
			{
				if (selected.contains(QString::fromStdString(m_models[size_t(row)].id)))
					m_table->selectRow(row);
			}
			m_table->setSelectionMode(mode);
			m_table->blockSignals(false);
			ShowDetails();
		}

		// Under the table: where the selected model is, or why it cannot be installed.
		void CModelSettingsDialog::ShowDetails()
		{
			const QModelIndexList rows = m_table->selectionModel()->selectedRows();
			QString text;
			if (rows.size() == 1 && size_t(rows[0].row()) < m_models.size())
			{
				const SModelChoice& model = m_models[size_t(rows[0].row())];
				const QString path = QDir::toNativeSeparators(QString::fromStdString(model.path));
				if (model.installed)
					text = tr("Installed in %1").arg(path);
				else if (model.install == SModelChoice::EInstall::Unavailable)
					text = QString::fromStdString(model.problem);
				else if (model.install == SModelChoice::EInstall::Convert)
					text = tr("No ready files are published for it yet: the original files are downloaded, converted with Python and then deleted. Goes to %1").arg(path);
				else
					text = tr("Goes to %1").arg(path);
			}
			m_details->setText(text);
		}

		void CModelSettingsDialog::OnSelectionChanged()
		{
			ShowDetails();
			OnTimer();
		}

		// ---- installing ----------------------------------------------------------------------

		void CModelSettingsDialog::Install(const std::vector<std::string>& ids)
		{
			ApplySetup();   // a field that was edited and not left yet
			ShowMessage(QString(), false);
			if (!m_settings->Install(ids))
				ShowMessage(tr("Wait until the models are checked, then try again."), false);
			OnTimer();
		}

		void CModelSettingsDialog::OnInstallSelected()
		{
			std::vector<std::string> ids;
			for (const QModelIndex& index : m_table->selectionModel()->selectedRows())
			{
				if (size_t(index.row()) < m_models.size() && !m_models[size_t(index.row())].installed)
					ids.push_back(m_models[size_t(index.row())].id);
			}
			if (!ids.empty())
				Install(ids);
		}

		void CModelSettingsDialog::OnInstallMissing()
		{
			std::vector<std::string> ids;
			for (const SModelChoice& model : m_models)
			{
				if (model.needed && !model.installed && model.install != SModelChoice::EInstall::Unavailable)
					ids.push_back(model.id);
			}
			if (!ids.empty())
				Install(ids);
		}

		void CModelSettingsDialog::OnStop()
		{
			m_settings->Cancel();
		}

		void CModelSettingsDialog::OnRefresh()
		{
			ApplySetup();
			m_settings->Refresh();
			OnTimer();
		}

		void CModelSettingsDialog::OnTimer()
		{
			typedef SModelInstallStatus::EState EState;
			typedef SModelInstallStatus::EResult EResult;
			SModelInstallStatus status;
			try
			{
				status = m_settings->GetStatus();
			}
			catch (const std::exception& exc)
			{
				ShowMessage(QString::fromUtf8(exc.what()), true);
				return;
			}

			if (status.checked && status.checkCount != m_checkCount)
			{
				m_checkCount = status.checkCount;
				FillTable(status);
			}

			// the log: only the lines that are new
			if (status.logCount != m_logCount)
			{
				const uint64_t added = status.logCount - m_logCount;
				const size_t first = added >= status.log.size() ? 0 : status.log.size() - size_t(added);
				for (size_t i = first; i < status.log.size(); ++i)
					m_log->appendPlainText(QString::fromStdString(status.log[i]));
				m_logCount = status.logCount;
			}

			// progress
			QString stage;
			if (status.state == EState::Checking)
				stage = tr("Checking what is installed...");
			else if (status.state == EState::Installing)
			{
				stage = QString::fromStdString(status.stage);
				if (status.total > 0)
				{
					stage += tr("   %1 of %2").arg(Size(status.done).isEmpty() ? tr("0 MB") : Size(status.done), Size(status.total));
					if (status.bytesPerSecond > 0.0)
						stage += tr("   %1/s").arg(Size(uint64_t(status.bytesPerSecond)));
				}
			}
			if (status.state == EState::Installing && status.total > 0)
			{
				m_progress->setRange(0, 1000);
				m_progress->setValue(int(double(status.done) * 1000.0 / double(status.total)));
			}
			else if (status.state != EState::Idle)
				m_progress->setRange(0, 0);   // busy, no amount known
			else
			{
				m_progress->setRange(0, 1000);
				m_progress->setValue(0);
			}
			if (stage != m_stage->text())
				m_stage->setText(stage);

			// a job ended: its outcome
			if (status.state == EState::Idle && m_lastState != EState::Idle)
			{
				if (!status.error.empty())
					ShowMessage(QString::fromStdString(status.error), true);
				else if (m_lastState == EState::Installing && status.lastResult == EResult::Succeeded)
					ShowMessage(tr("Installed."), false);
				else if (m_lastState == EState::Installing && status.lastResult == EResult::Cancelled)
					ShowMessage(tr("Stopped. What was downloaded is kept; installing again continues from there."), false);
			}
			m_lastState = status.state;

			// what can be pressed
			const bool idle = status.state == EState::Idle;
			bool selectedMissing = false;
			for (const QModelIndex& index : m_table->selectionModel()->selectedRows())
			{
				if (size_t(index.row()) < m_models.size())
				{
					const SModelChoice& model = m_models[size_t(index.row())];
					selectedMissing = selectedMissing || (!model.installed && model.install != SModelChoice::EInstall::Unavailable);
				}
			}
			bool anyMissing = false;
			for (const SModelChoice& model : m_models)
				anyMissing = anyMissing || (model.needed && !model.installed && model.install != SModelChoice::EInstall::Unavailable);
			m_installSelected->setEnabled(idle && selectedMissing);
			m_installMissing->setEnabled(idle && anyMissing);
			m_stop->setEnabled(status.state == EState::Installing);
			m_refresh->setEnabled(idle);
			for (QWidget* widget : { static_cast<QWidget*>(m_root), static_cast<QWidget*>(m_browseRoot), static_cast<QWidget*>(m_defaultRoot),
				static_cast<QWidget*>(m_threads) })
				widget->setEnabled(idle);
			m_gpu->setEnabled(idle && (!m_setup.gpuName.empty() || m_setup.useGpu));   // it can always be switched off
			for (QWidget* widget : { static_cast<QWidget*>(m_python), static_cast<QWidget*>(m_browsePython), static_cast<QWidget*>(m_seed),
				static_cast<QWidget*>(m_browseSeed) })
				widget->setEnabled(idle && m_setup.canConvert);
		}

		void CModelSettingsDialog::ShowMessage(const QString& text, bool problem)
		{
			m_message->setText(text);
			m_message->setStyleSheet(problem ? QStringLiteral("color: #c62828;") : QString());
		}

		// Close. An installation is stopped first, after asking (what was downloaded is kept).
		void CModelSettingsDialog::reject()
		{
			if (m_lastState == SModelInstallStatus::EState::Installing)
			{
				const QMessageBox::StandardButton answer = QMessageBox::question(this, tr("Model settings"),
					tr("Models are being installed. Stop the installation and close?\nWhat was downloaded is kept; installing again continues from there."),
					QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
				if (answer != QMessageBox::Yes)
					return;
				m_settings->Cancel();
			}
			else
				ApplySetup();   // a field that was edited and not left yet
			m_timer->stop();
			QDialog::reject();
		}
	}
}
