#pragma once

#include "resource.h"
#include "AudioSettings.h"
#include "ModelInstallController.h"

#include "Core/Downloader/ModelCatalog.h"

#include <cmath>
#include <filesystem>
#include <memory>

namespace LanguageTrainer
{
	namespace testapp
	{
		// Models > Download models...: the catalogue with what is installed, the folders,
		// and Install (download the ready files, or the originals + conversion with Python)
		// with progress and the converter's output. All work is in CModelInstallController;
		// the dialog forwards clicks and polls it from a timer.
		class CModelsDlg : public CDialogImpl<CModelsDlg>
		{
		public:
			enum { IDD = IDD_MODELS };

			explicit CModelsDlg(const SModelSettings& settings)
				: m_settings(settings)
			{
			}

			const SModelSettings& GetSettings() const { return m_settings; }

			// The folder of the phoneme recognizer when this dialog installed it, else empty.
			const std::string& GetInstalledAsrPath() const { return m_installedAsrPath; }
			// The same for Kokoro text-to-speech.
			const std::string& GetInstalledTtsPath() const { return m_installedTtsPath; }

			// Defaults for empty settings.
			static std::string DefaultRoot()
			{
#ifdef LANGUAGETRAINER_SOURCE_DIR
				std::string root = std::string(LANGUAGETRAINER_SOURCE_DIR) + "/models";
#else
				std::string root = "models";
#endif
				for (char& c : root)
				{
					if (c == '/')
						c = '\\';
				}
				return root;
			}

			// The environment tools/export_wav2vec2.bat creates, when it exists; else "python" from PATH.
			static std::string DefaultPython()
			{
#ifdef LANGUAGETRAINER_TOOLS_DIR
				std::string python = std::string(LANGUAGETRAINER_TOOLS_DIR) + "/.venv-export/Scripts/python.exe";
				for (char& c : python)
				{
					if (c == '/')
						c = '\\';
				}
				std::error_code ec;
				if (std::filesystem::is_regular_file(std::filesystem::u8path(python), ec))
					return python;
#endif
				return "python";
			}

			static std::string ScriptPath()
			{
#ifdef LANGUAGETRAINER_TOOLS_DIR
				return std::string(LANGUAGETRAINER_TOOLS_DIR) + "/export_wav2vec2.py";
#else
				return "tools/export_wav2vec2.py";
#endif
			}

			BEGIN_MSG_MAP(CModelsDlg)
				MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
				MESSAGE_HANDLER(WM_TIMER, OnTimer)
				MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
				COMMAND_ID_HANDLER(IDC_MODELS_ROOT_BROWSE, OnBrowseRoot)
				COMMAND_ID_HANDLER(IDC_MODELS_PYTHON_BROWSE, OnBrowsePython)
				COMMAND_ID_HANDLER(IDC_MODELS_SEED_BROWSE, OnBrowseSeed)
				COMMAND_ID_HANDLER(IDC_MODELS_CHECK, OnCheck)
				COMMAND_ID_HANDLER(IDC_MODELS_INSTALL, OnInstall)
				COMMAND_ID_HANDLER(IDCANCEL, OnClose)
				NOTIFY_HANDLER(IDC_MODELS_LIST, LVN_ITEMCHANGED, OnSelectionChanged)
			END_MSG_MAP()

		private:
			typedef CModelInstallController::EState EState;
			typedef CModelInstallController::EResult EResult;

			enum
			{
				TimerId = 1,
				TimerMs = 100,
				ProgressRange = 1000
			};

			static const char* AsrModelId() { return "wav2vec2-phoneme"; }
		public:
			static const char* TtsModelId() { return "kokoro-en"; }
		private:

			LRESULT OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& /*bHandled*/)
			{
				m_list.Attach(GetDlgItem(IDC_MODELS_LIST));
				m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
				m_list.InsertColumn(0, L"Model", LVCFMT_LEFT, 190);
				m_list.InsertColumn(1, L"Size", LVCFMT_RIGHT, 80);
				m_list.InsertColumn(2, L"Status", LVCFMT_LEFT, 210);
				m_progress.Attach(GetDlgItem(IDC_MODELS_PROGRESS));
				m_progress.SetRange32(0, ProgressRange);
				m_log.Attach(GetDlgItem(IDC_MODELS_LOG));

				SetDlgItemText(IDC_MODELS_ROOT, Utf8ToWide(m_settings.root.empty() ? DefaultRoot() : m_settings.root).c_str());
				SetDlgItemText(IDC_MODELS_PYTHON, Utf8ToWide(m_settings.python).c_str());
				SetDlgItemText(IDC_MODELS_SEED, Utf8ToWide(m_settings.seed).c_str());
				CEdit(GetDlgItem(IDC_MODELS_PYTHON)).SetCueBannerText(L"tools\\.venv-export (made by export_wav2vec2.bat), else python from PATH", TRUE);
				CEdit(GetDlgItem(IDC_MODELS_SEED)).SetCueBannerText(L"a folder that already has some of the files (Hugging Face snapshot)", TRUE);

				m_controller.reset(new CModelInstallController(core::downloader::GetDefaultCatalog()));
				m_controller->Refresh(ReadConfig());
				SetTimer(TimerId, TimerMs);
				UpdateUi();
				return TRUE;
			}

			LRESULT OnDestroy(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL& bHandled)
			{
				KillTimer(TimerId);
				m_controller.reset();   // cancels and joins a running job
				bHandled = FALSE;
				return 0;
			}

			LRESULT OnTimer(UINT /*uMsg*/, WPARAM wParam, LPARAM /*lParam*/, BOOL& bHandled)
			{
				if (wParam != TimerId || !m_controller)
				{
					bHandled = FALSE;
					return 0;
				}
				UpdateUi();
				return 0;
			}

			LRESULT OnBrowseRoot(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (BrowseFolder(IDC_MODELS_ROOT, L"Choose the folder for the models"))
					Recheck();
				return 0;
			}

			LRESULT OnBrowseSeed(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (BrowseFolder(IDC_MODELS_SEED, L"Choose a folder that already has original model files"))
					Recheck();
				return 0;
			}

			LRESULT OnBrowsePython(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				CFileDialog dialog(TRUE, L"exe", nullptr, OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY,
					L"Python (python.exe)\0python*.exe\0All programs (*.exe)\0*.exe\0", m_hWnd);
				if (dialog.DoModal() == IDOK)
				{
					SetDlgItemText(IDC_MODELS_PYTHON, dialog.m_szFileName);
					Recheck();
				}
				return 0;
			}

			LRESULT OnCheck(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				Recheck();
				return 0;
			}

			LRESULT OnInstall(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (!m_controller)
					return 0;
				const CModelInstallController::SStatus status = m_controller->GetStatus();
				if (status.state == EState::Installing)
				{
					m_controller->Cancel();
					return 0;
				}
				if (status.state != EState::Idle)
					return 0;

				// The selected model if it can be installed, else everything missing.
				std::vector<std::string> ids;
				const int selected = m_list.GetSelectedIndex();
				if (selected >= 0 && size_t(selected) < status.models.size())
				{
					const CModelInstallController::SModelRow& row = status.models[size_t(selected)];
					if (!row.installed && row.route != core::models::EInstallRoute::None)
						ids.push_back(row.id);
				}
				SaveSettings();
				m_log.ResetContent();
				m_logShown = status.logCount;
				m_controller->Install(ReadConfig(), ids);
				UpdateUi();
				return 0;
			}

			LRESULT OnClose(WORD /*wNotifyCode*/, WORD wID, HWND /*hWndCtl*/, BOOL& /*bHandled*/)
			{
				if (m_controller && m_controller->GetStatus().state == EState::Installing)
				{
					if (MessageBox(L"Stop the installation?\n\nWhat has been downloaded is kept; Install continues from there next time.",
						L"Models", MB_YESNO | MB_ICONQUESTION) != IDYES)
						return 0;
					m_controller->Cancel();
				}
				SaveSettings();
				EndDialog(wID);
				return 0;
			}

			LRESULT OnSelectionChanged(int /*idCtrl*/, LPNMHDR /*pnmh*/, BOOL& /*bHandled*/)
			{
				m_detailsText.clear();   // forces the details line to refresh
				UpdateUi();
				return 0;
			}

		private:
			std::string ReadText(int id)
			{
				CWindow edit = GetDlgItem(id);
				std::wstring text(size_t(edit.GetWindowTextLength()) + 1, L'\0');
				text.resize(size_t(edit.GetWindowText(&text[0], int(text.size()))));
				const size_t first = text.find_first_not_of(L" \t\"");
				const size_t last = text.find_last_not_of(L" \t\"");
				return first == std::wstring::npos ? std::string() : WideToUtf8(text.substr(first, last - first + 1));
			}

			SModelInstallConfig ReadConfig()
			{
				SModelInstallConfig config;
				config.root = ReadText(IDC_MODELS_ROOT);
				if (config.root.empty())
					config.root = DefaultRoot();
				config.python = ReadText(IDC_MODELS_PYTHON);
				if (config.python.empty())
					config.python = DefaultPython();
				config.seed = ReadText(IDC_MODELS_SEED);
				config.script = ScriptPath();
				return config;
			}

			void SaveSettings()
			{
				m_settings.root = ReadText(IDC_MODELS_ROOT);
				if (m_settings.root == DefaultRoot())
					m_settings.root.clear();
				m_settings.python = ReadText(IDC_MODELS_PYTHON);
				m_settings.seed = ReadText(IDC_MODELS_SEED);
			}

			void Recheck()
			{
				if (m_controller && m_controller->Refresh(ReadConfig()))
					UpdateUi();
			}

			bool BrowseFolder(int editId, const wchar_t* title)
			{
				CFolderDialog dialog(m_hWnd, title, BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE);
				const std::wstring current = Utf8ToWide(ReadText(editId));
				if (!current.empty())
					dialog.SetInitialFolder(current.c_str());
				if (dialog.DoModal() != IDOK)
					return false;
				SetDlgItemText(editId, dialog.GetFolderPath());
				return true;
			}

			static std::wstring Megabytes(uint64_t bytes)
			{
				wchar_t text[32] = {};
				if (bytes >= 1000000000ull)
					swprintf_s(text, L"%.2f GB", double(bytes) / 1e9);
				else
					swprintf_s(text, L"%.1f MB", double(bytes) / 1e6);
				return text;
			}

			static std::wstring StatusText(const CModelInstallController::SModelRow& row)
			{
				if (row.installed)
					return L"Installed";
				switch (row.route)
				{
				case core::models::EInstallRoute::Download:
					return L"Not installed - will download";
				case core::models::EInstallRoute::Convert:
					return L"Not installed - will download and convert";
				default:
					return L"Cannot install (see below)";
				}
			}

			void UpdateList(const CModelInstallController::SStatus& status)
			{
				// Rebuild only when something changed, keeping the selection.
				std::wstring signature;
				for (const CModelInstallController::SModelRow& row : status.models)
					signature += Utf8ToWide(row.id) + L"|" + StatusText(row) + L"|" + std::to_wstring(row.size) + L"\n";
				if (signature == m_listSignature)
					return;
				m_listSignature = signature;

				const int selected = m_list.GetSelectedIndex();
				m_list.DeleteAllItems();
				for (size_t i = 0; i < status.models.size(); ++i)
				{
					const CModelInstallController::SModelRow& row = status.models[i];
					m_list.InsertItem(int(i), Utf8ToWide(row.name).c_str());
					m_list.SetItemText(int(i), 1, row.size > 0 ? Megabytes(row.size).c_str() : L"");
					m_list.SetItemText(int(i), 2, StatusText(row).c_str());
				}
				if (!status.models.empty())
					m_list.SelectItem(selected >= 0 && size_t(selected) < status.models.size() ? selected : 0);
				m_detailsText.clear();
			}

			void UpdateDetails(const CModelInstallController::SStatus& status)
			{
				std::wstring text;
				const int selected = m_list.GetSelectedIndex();
				if (selected >= 0 && size_t(selected) < status.models.size())
				{
					const CModelInstallController::SModelRow& row = status.models[size_t(selected)];
					if (row.installed)
						text = L"In " + Utf8ToWide(row.path);
					else if (row.route == core::models::EInstallRoute::None)
						text = Utf8ToWide(row.reason);
					else if (row.route == core::models::EInstallRoute::Convert)
						text = L"No ready ONNX files are published for it: the original weights are downloaded and converted with Python, then deleted. Goes to "
							+ Utf8ToWide(row.path);
					else
						text = L"Goes to " + Utf8ToWide(row.path);
				}
				else if (!status.checked)
					text = L"Checking...";
				if (text != m_detailsText)
				{
					SetDlgItemText(IDC_MODELS_DETAILS, text.c_str());
					m_detailsText = text;
				}
			}

			void UpdateProgress(const CModelInstallController::SStatus& status)
			{
				std::wstring stage;
				int position = 0;
				bool marquee = false;
				if (status.state == EState::Checking)
				{
					stage = L"Checking what is installed and whether Python can convert...";
					marquee = true;
				}
				else if (status.state == EState::Installing)
				{
					if (status.total > 0)
					{
						wchar_t line[256] = {};
						std::wstring speed;
						if (status.bytesPerSecond > 0.0)
						{
							const double left = double(status.total - (std::min)(status.done, status.total)) / status.bytesPerSecond;
							wchar_t rate[96] = {};
							swprintf_s(rate, L", %s/s, about %.0f s left", Megabytes(uint64_t(status.bytesPerSecond)).c_str(), std::ceil(left));
							speed = rate;
						}
						swprintf_s(line, L"%s of %s%s", Megabytes(status.done).c_str(), Megabytes(status.total).c_str(), speed.c_str());
						stage = Utf8ToWide(status.stage) + L"  -  " + line;
						position = int(double(status.done) / double(status.total) * ProgressRange);
					}
					else
					{
						stage = status.stage.empty() ? std::wstring(L"Starting...") : Utf8ToWide(status.stage);
						marquee = true;   // converting: no byte count
					}
				}
				else
				{
					switch (status.lastResult)
					{
					case EResult::Succeeded:
						stage = L"Installed.";
						position = ProgressRange;
						break;
					case EResult::Cancelled:
						stage = L"Stopped. What was downloaded is kept; Install continues from there.";
						break;
					case EResult::Failed:
						stage = L"Failed: " + Utf8ToWide(status.error);
						break;
					case EResult::None:
						if (!status.error.empty())
							stage = L"Error: " + Utf8ToWide(status.error);
						break;
					}
				}

				if (marquee != m_marquee)
				{
					m_progress.ModifyStyle(marquee ? 0 : PBS_MARQUEE, marquee ? PBS_MARQUEE : 0);
					m_progress.SetMarquee(marquee ? TRUE : FALSE, 30);
					m_marquee = marquee;
				}
				if (!marquee)
					m_progress.SetPos(position);
				if (stage != m_stageText)
				{
					SetDlgItemText(IDC_MODELS_STAGE, stage.c_str());
					m_stageText = stage;
				}
			}

			void UpdateLog(const CModelInstallController::SStatus& status)
			{
				if (status.logCount == m_logShown)
					return;
				// status.log holds the last lines; the first one is number logCount - log.size().
				const uint64_t first = status.logCount - status.log.size();
				const uint64_t from = m_logShown > first ? m_logShown : first;
				for (uint64_t n = from; n < status.logCount; ++n)
					m_log.AddString(Utf8ToWide(status.log[size_t(n - first)]).c_str());
				while (m_log.GetCount() > 500)
					m_log.DeleteString(0);
				m_log.SetTopIndex(m_log.GetCount() - 1);
				m_logShown = status.logCount;
			}

			void UpdateUi()
			{
				if (!m_controller)
					return;
				const CModelInstallController::SStatus status = m_controller->GetStatus();
				UpdateList(status);
				UpdateDetails(status);
				UpdateProgress(status);
				UpdateLog(status);

				// The phoneme recognizer or Kokoro was just installed: the main window loads it.
				if (m_lastState == EState::Installing && status.state == EState::Idle && status.lastResult == EResult::Succeeded)
				{
					for (const CModelInstallController::SModelRow& row : status.models)
					{
						if (row.id == AsrModelId() && row.installed)
							m_installedAsrPath = row.path;
						if (row.id == TtsModelId() && row.installed)
							m_installedTtsPath = row.path;
					}
				}

				const bool idle = status.state == EState::Idle;
				const bool installing = status.state == EState::Installing;
				bool installable = false;
				for (const CModelInstallController::SModelRow& row : status.models)
					installable = installable || (!row.installed && row.route != core::models::EInstallRoute::None);

				if (!m_buttonsSet || status.state != m_lastState || installable != m_lastInstallable)
				{
					SetDlgItemText(IDC_MODELS_INSTALL, installing ? L"Stop" : L"Install");
					GetDlgItem(IDC_MODELS_INSTALL).EnableWindow(installing || (idle && installable));
					GetDlgItem(IDC_MODELS_CHECK).EnableWindow(idle);
					for (int id : { IDC_MODELS_ROOT, IDC_MODELS_ROOT_BROWSE, IDC_MODELS_PYTHON, IDC_MODELS_PYTHON_BROWSE, IDC_MODELS_SEED, IDC_MODELS_SEED_BROWSE })
						GetDlgItem(id).EnableWindow(idle);
					m_lastState = status.state;
					m_lastInstallable = installable;
					m_buttonsSet = true;
				}
			}

		private:
			SModelSettings m_settings;
			std::unique_ptr<CModelInstallController> m_controller;
			std::string m_installedAsrPath;
			std::string m_installedTtsPath;

			CListViewCtrl m_list;
			CProgressBarCtrl m_progress;
			CListBox m_log;

			std::wstring m_listSignature;
			std::wstring m_detailsText;
			std::wstring m_stageText;
			uint64_t m_logShown = 0;
			bool m_marquee = false;
			EState m_lastState = EState::Idle;
			bool m_lastInstallable = false;
			bool m_buttonsSet = false;
		};
	}
}
