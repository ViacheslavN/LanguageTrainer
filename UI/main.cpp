#include "MainWindow.h"

#include "CoreBridge.h"

#include <QApplication>
#include <QMessageBox>

#include <exception>
#include <memory>

int main(int argc, char* argv[])
{
	QApplication app(argc, argv);
	QApplication::setApplicationName(QStringLiteral("LanguageTrainer"));
	QApplication::setOrganizationName(QStringLiteral("LanguageTrainer"));

	// Core: the settings, the devices, the models. Destroyed after the window.
	std::unique_ptr<LanguageTrainer::ui::IAppBridge> core;
	try
	{
		core = LanguageTrainer::ui::CreateAppBridge();
	}
	catch (const std::exception& exc)
	{
		QMessageBox::critical(nullptr, QStringLiteral("LanguageTrainer"),
			QStringLiteral("LanguageTrainer cannot start:\n%1").arg(QString::fromUtf8(exc.what())));
		return 1;
	}

	LanguageTrainer::ui::CMainWindow window(*core);
	window.show();
	return QApplication::exec();
}
