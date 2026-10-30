// LanguageTrainer WTL test application: a window to try the Core features with a UI.
// First page: Tools > Settings... - audio devices and tests (Teams-like).

#include "stdafx.h"
#include "MainFrame.h"

CAppModule _Module;

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, LPWSTR /*lpCmdLine*/, int nCmdShow)
{
	// The UI thread is an STA. The WASAPI devices run their own MTA threads.
	HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	ATLASSERT(SUCCEEDED(hr));

	AtlInitCommonControls(ICC_BAR_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES);

	hr = _Module.Init(nullptr, hInstance);
	ATLASSERT(SUCCEEDED(hr));
	(void)hr;

	int result = 0;
	{
		CMessageLoop loop;
		_Module.AddMessageLoop(&loop);

		LanguageTrainer::testapp::CMainFrame frame;
		if (frame.CreateEx() == nullptr)
		{
			ATLTRACE(L"Main window creation failed\n");
			result = 1;
		}
		else
		{
			frame.ResizeClient(640, 360);
			frame.CenterWindow();
			frame.ShowWindow(nCmdShow);
			result = loop.Run();
		}

		_Module.RemoveMessageLoop();
	}

	_Module.Term();
	::CoUninitialize();
	return result;
}
