#pragma once

// WTL test application. Windows 7+ API set.
#ifndef WINVER
#define WINVER          0x0601
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT    0x0601
#endif
#ifndef _WIN32_IE
#define _WIN32_IE       0x0700
#endif
#define _RICHEDIT_VER   0x0500

#include <atlbase.h>
#include <atlapp.h>

extern CAppModule _Module;

#include <atlwin.h>
#include <atlgdi.h>
#include <atlframe.h>
#include <atlctrls.h>
#include <atldlgs.h>

// Common controls 6 (themed buttons, progress bar). CMake/MSVC adds its own
// manifest, so the dependency goes in through the linker, not a manifest resource.
#if defined(_MSC_VER)
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

#include <string>
#include <vector>
