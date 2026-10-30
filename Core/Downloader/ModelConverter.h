#pragma once

#include "Core/Common/Cancel.h"
#include "Core/Common/Progress.h"

#include <memory>
#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			// Builds a model's runtime files (e.g. model.onnx) from its original files.
			// SModelConversion::converter names the converter a catalogue entry needs.
			class IModelConverter
			{
			public:
				virtual ~IModelConverter() = default;

				virtual std::string GetName() const = 0;    // "wav2vec2-onnx"

				// Whether Convert() can run on this machine; 'reason' says why not
				// ("python.exe not found", "torch is not installed"). The answer is cached.
				virtual bool IsAvailable(std::string& reason) = 0;

				// Converts the originals in 'sourceDir' and writes the results into 'outputDir'
				// (created; may already hold leftovers). 'modelName' is what the results call
				// the model (the upstream repository). Progress lines go to 'progress' with
				// total 0. Returns false when cancelled. Throws CommonLib::CExcBase on failure.
				virtual bool Convert(const std::string& sourceDir, const std::string& outputDir, const std::string& modelName,
					common::IProgressListener* progress, const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<IModelConverter> IModelConverterPtr;
		}
	}
}
