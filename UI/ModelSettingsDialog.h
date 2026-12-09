#pragma once

#include "CoreBridge.h"

#include <QDialog>

#include <memory>

class QCheckBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;

namespace LanguageTrainer
{
	namespace ui
	{
		// Model settings: where the models are, which are installed, installing the rest.
		//
		//   Models folder  [ path                               ] [Browse...] [Default]
		//   Model | Used for | Size | Status                       (the catalogue)
		//   [Install selected] [Install all needed] [Stop]          progress, speed
		//   log of the installation
		//   Advanced: threads; graphics card; Python and a folder of originals for models that are converted
		//
		// Changes to the folder and the advanced values are saved as they are made;
		// checking and installing run in the background.
		class CModelSettingsDialog : public QDialog
		{
			Q_OBJECT

		public:
			CModelSettingsDialog(std::unique_ptr<IModelSettings> settings, QWidget* parent = nullptr);
			~CModelSettingsDialog() override;

			void reject() override;   // Close (asks first while installing)

		private slots:
			void OnBrowseRoot();
			void OnDefaultRoot();
			void OnBrowsePython();
			void OnBrowseSeed();
			void OnSetupEdited();
			void OnInstallSelected();
			void OnInstallMissing();
			void OnStop();
			void OnRefresh();
			void OnSelectionChanged();
			void OnTimer();

		private:
			void ShowSetup();
			void ApplySetup();
			void FillTable(const SModelInstallStatus& status);
			void ShowDetails();
			void Install(const std::vector<std::string>& ids);
			void ShowMessage(const QString& text, bool problem);
			static QString Size(uint64_t bytes);

		private:
			enum { TimerMs = 200 };

			std::unique_ptr<IModelSettings> m_settings;
			SModelSetup m_setup;                 // as saved
			std::vector<SModelChoice> m_models;  // the table's rows

			QLineEdit* m_root = nullptr;
			QPushButton* m_browseRoot = nullptr;
			QPushButton* m_defaultRoot = nullptr;
			QTableWidget* m_table = nullptr;
			QLabel* m_details = nullptr;
			QPushButton* m_installSelected = nullptr;
			QPushButton* m_installMissing = nullptr;
			QPushButton* m_stop = nullptr;
			QPushButton* m_refresh = nullptr;
			QProgressBar* m_progress = nullptr;
			QLabel* m_stage = nullptr;
			QPlainTextEdit* m_log = nullptr;
			QLabel* m_message = nullptr;
			QGroupBox* m_advanced = nullptr;
			QSpinBox* m_threads = nullptr;
			QCheckBox* m_gpu = nullptr;
			QLabel* m_gpuName = nullptr;
			QLineEdit* m_python = nullptr;
			QPushButton* m_browsePython = nullptr;
			QLineEdit* m_seed = nullptr;
			QPushButton* m_browseSeed = nullptr;
			QTimer* m_timer = nullptr;

			bool m_showing = false;              // ShowSetup() is filling the fields
			uint64_t m_checkCount = ~uint64_t(0);
			uint64_t m_logCount = 0;
			SModelInstallStatus::EState m_lastState = SModelInstallStatus::EState::Idle;
		};
	}
}
