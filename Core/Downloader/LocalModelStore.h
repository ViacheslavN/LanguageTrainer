#pragma once

#include "Core/Models/ModelStore.h"
#include "HttpClient.h"
#include "ModelConverter.h"

#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			struct SModelStoreConfig
			{
				std::string root;                              // UTF-8; one directory per model under it
				std::vector<models::SModelInfo> catalog;       // usually GetDefaultCatalog()
				IHttpClientPtr http;                           // nullptr: CreateHttpClient()
				std::vector<IModelConverterPtr> converters;    // matched by SModelConversion::converter
				uint32_t downloadAttempts = 4;
				// Folders that may already hold some files (e.g. a Hugging Face cache snapshot
				// of the same commit): a file with the same name, size and SHA-256 is copied
				// from there instead of downloaded. Files without a hash in the catalogue are
				// never taken from a seed folder.
				std::vector<std::string> seedDirectories;
			};

			// IModelStore on the local disk:
			//   <root>/<id>/                 the installed files (installedFiles)
			//   <root>/<id>/.installed.json  manifest: written last, so a model is installed
			//                                exactly when it exists and the sizes match
			//   <root>/<id>/.source/         originals while converting (removed afterwards)
			//   <root>/<id>/.convert/        converter output before it is moved into place
			// Install() and the queries may run on different threads; two Install() calls
			// for the same model at once are not supported.
			models::IModelStorePtr CreateLocalModelStore(const SModelStoreConfig& config);
		}
	}
}
