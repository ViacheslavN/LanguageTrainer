#pragma once

#include "HttpClient.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			// https://huggingface.co/{repo}/resolve/{revision}/{path}. Pin 'revision' to a
			// commit hash so a model update upstream cannot change the files under us.
			std::string HuggingFaceUrl(const std::string& repo, const std::string& revision, const std::string& path);

			struct SHuggingFaceFileInfo
			{
				int status = 0;            // of the HEAD request
				uint64_t size = 0;
				std::string sha256;        // for LFS files (large weights); empty for small git files
				std::string commit;        // X-Repo-Commit: what 'revision' resolved to
			};

			// HEAD without following the redirect: Hugging Face reports the size and, for LFS
			// files, the SHA-256 on the 302 to its CDN. Used to fill in or check a catalogue.
			SHuggingFaceFileInfo QueryHuggingFaceFile(IHttpClient& http, const std::string& repo,
				const std::string& revision, const std::string& path);
		}
	}
}
