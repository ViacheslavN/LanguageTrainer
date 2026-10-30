#pragma once

#include "Core/Models/ModelStore.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			struct SHuggingFaceFile
			{
				std::string path;          // in the repository
				uint64_t size = 0;
				std::string sha256;
			};

			// Catalogue files for one pinned Hugging Face revision (relativePath = path).
			std::vector<models::SModelFile> MakeHuggingFaceFiles(const std::string& repo, const std::string& revision,
				const std::vector<SHuggingFaceFile>& files);

			// The models LanguageTrainer uses, pinned to commits with sizes and hashes:
			//   "wav2vec2-phoneme"  facebook/wav2vec2-xlsr-53-espeak-cv-ft, converted to ONNX
			//                       (no ready ONNX source yet; see SetReadySource below).
			//   "kokoro-en"         onnx-community/Kokoro-82M-v1.0-ONNX: model, config and the
			//                       English voices (optional; text-to-speech).
			std::vector<models::SModelInfo> GetDefaultCatalog();

			// Gives a catalogue entry ready files (e.g. after uploading tools/export_wav2vec2.py's
			// output to your own repository), so Install() downloads them instead of converting.
			// Returns false when 'id' is not in the catalogue.
			bool SetReadySource(std::vector<models::SModelInfo>& catalog, const std::string& id,
				const std::vector<models::SModelFile>& files);
		}
	}
}
