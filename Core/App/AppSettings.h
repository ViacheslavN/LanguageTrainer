#pragma once

#include "AppContext.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			// The whole settings file (internal to AppLib).
			struct SAppSettings
			{
				SAudioSettings audio;
				SLearningSettings learning;
				SModelSettings models;
			};

			// Reads <settingsFile>. A missing file gives the defaults; so does a damaged one,
			// with 'problem' saying what was wrong (the file is then left alone until the next
			// save). Unknown keys are ignored, missing ones keep their defaults, and values out
			// of range are replaced by their defaults.
			SAppSettings LoadSettings(const std::string& settingsFile, std::string& problem);

			// Writes the file through a temporary one, so a crash never leaves half a file.
			// Throws CommonLib::CExcBase.
			void SaveSettings(const std::string& settingsFile, const SAppSettings& settings);

			// Throw CommonLib::CExcBase naming the value that is out of range.
			void Validate(const SAudioSettings& settings);
			void Validate(const SLanguageSettings& settings);
			void Validate(const SModelSettings& settings);
		}
	}
}
