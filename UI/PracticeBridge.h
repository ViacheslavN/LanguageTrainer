#pragma once

// Internal to UiCoreLib (includes Core): the exercises behind IPracticeSession, IDictation and IRetelling.

#include "CoreBridge.h"

#include "Core/App/AppContext.h"

namespace LanguageTrainer
{
	namespace ui
	{
		// A session of the context's current language. The practice text is kept in
		// <dataDir>/practice-text.txt. Throws CommonLib::CExcBase (no microphone, no speaker).
		std::unique_ptr<IPracticeSession> CreatePracticeSession(const core::app::IAppContextPtr& context);

		// A dictation reader of the context's current language. The text read last is kept in
		// <dataDir>/dictation-text.txt. Throws CommonLib::CExcBase (no speaker).
		std::unique_ptr<IDictation> CreateDictation(const core::app::IAppContextPtr& context);

		// The Retelling exercise of the context's current language. The text is kept in
		// <dataDir>/retelling-text.txt. Throws CommonLib::CExcBase (no microphone, no speaker).
		std::unique_ptr<IRetelling> CreateRetelling(const core::app::IAppContextPtr& context);
	}
}
