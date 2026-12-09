#pragma once

#include <QMainWindow>

class QComboBox;
class QLabel;
class QListWidget;
class QStackedWidget;

namespace LanguageTrainer
{
	namespace ui
	{
		class IAppBridge;
		class CListenRepeatView;
		class CDictationView;
		class CRetellingView;

		// The application window:
		//
		//   [Device settings]   [language to learn v]
		//   ---------------------------------------------
		//   Listen, Repeat    |
		//   Retelling         |   the selected exercise's
		//   Grammar           |   own view
		//   Error correction  |
		//   Dictation         |
		//   Progress          |
		//
		// Listen, Repeat, Retelling and Dictation are built; the other views are placeholders until each exercise is.
		class CMainWindow : public QMainWindow
		{
			Q_OBJECT

		public:
			// 'core' outlives the window.
			explicit CMainWindow(IAppBridge& core, QWidget* parent = nullptr);

		private slots:
			void OnDeviceSettings();
			void OnModelSettings();
			void OnLanguageChanged(int index);
			void OnViewChanged(int index);

		private:
			QWidget* CreateTopBar();
			void AddView(const QString& title, const QString& description);
			void closeEvent(QCloseEvent* event) override;
			void CloseExercises();
			void OpenExercises();

		private:
			IAppBridge& m_core;
			QComboBox* m_languages = nullptr;
			QLabel* m_devices = nullptr;      // status bar: the devices in use
			QListWidget* m_navigation = nullptr;
			QStackedWidget* m_views = nullptr;
			CListenRepeatView* m_practice = nullptr;
			CDictationView* m_dictation = nullptr;
			CRetellingView* m_retelling = nullptr;
		};
	}
}
