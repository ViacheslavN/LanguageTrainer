#pragma once

#include "Core/Common/Cancel.h"
#include "Core/Common/Progress.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace models
		{
			// What a refusal to download means (reference first_run.py levels).
			enum class EModelRequirement
			{
				Required,     // no app without it: Download or Quit
				Optional,     // refusing turns the feature off (LLM -> phrases from the text)
				Translation   // refusing turns translation off
			};

			struct SModelFile
			{
				std::string url;           // https://huggingface.co/{repo}/resolve/{commit}/{file}
				std::string relativePath;  // where it goes under the model's directory
				uint64_t size = 0;
				std::string sha256;        // verified after download; empty = size check only
			};

			// How to build a model whose ready (ONNX) files are not published: download the
			// original files and run a converter over them.
			struct SModelConversion
			{
				std::string converter;                 // IModelConverter::GetName(), e.g. "wav2vec2-onnx"
				std::string sourceName;                // what is converted, for messages ("facebook/wav2vec2-...")
				std::vector<SModelFile> sourceFiles;   // the originals (PyTorch weights, configs)

				bool IsDefined() const { return !converter.empty() && !sourceFiles.empty(); }
			};

			// One entry of the model catalogue (reference models_info.py): the single place a
			// repository, a pinned revision and the file list are written down.
			struct SModelInfo
			{
				std::string id;            // "wav2vec2-phoneme", "kokoro-en", "nllb-600m", "llama-3.2-3b-q4"
				std::string displayName;
				std::string usage;         // which module needs it ("asr", "tts", "translation", "llm")
				EModelRequirement requirement = EModelRequirement::Required;

				// Ready-to-use files (e.g. model.onnx from a repository the export was uploaded
				// to). Preferred when present.
				std::vector<SModelFile> files;
				// Otherwise built locally from the originals.
				SModelConversion conversion;
				// What an installed model consists of (relative paths). Defaults to 'files'.
				std::vector<std::string> installedFiles;

				uint64_t TotalSize() const   // download size of the preferred route
				{
					uint64_t total = 0;
					for (const SModelFile& file : files.empty() ? conversion.sourceFiles : files)
						total += file.size;
					return total;
				}
			};

			enum class EInstallRoute
			{
				None,        // neither ready files nor a usable converter
				Download,    // ready files
				Convert      // originals + converter
			};

			// Local model cache: what is installed, where, and fetching (and building) the rest.
			class IModelStore
			{
			public:
				virtual ~IModelStore() = default;

				virtual std::vector<SModelInfo> GetCatalog() const = 0;
				virtual std::string GetRoot() const = 0;

				// The install manifest is present and every installed file has its size.
				virtual bool IsInstalled(const std::string& id) const = 0;
				virtual std::string GetPath(const std::string& id) const = 0; // the model's directory

				// How Install() would get the model; 'reason' explains None (e.g. "Python with
				// torch is needed to convert ..."). May take seconds the first time (it checks
				// the converter), so call it from a worker.
				virtual EInstallRoute GetInstallRoute(const std::string& id, std::string& reason) = 0;

				// Installs the models in 'ids' that are not installed yet: downloads the ready
				// files, or downloads the originals and converts them. Downloads resume after
				// a cancel or failure; hashes are verified. Returns false when cancelled.
				// Throws CommonLib::CExcBase on network, verification or conversion errors.
				virtual bool Install(const std::vector<std::string>& ids, common::IProgressListener* progress,
					const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<IModelStore> IModelStorePtr;
		}
	}
}
