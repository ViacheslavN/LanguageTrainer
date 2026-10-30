#include "HuggingFace.h"

#include <cctype>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace
			{
				std::string StripQuotes(std::string value)
				{
					if (value.size() >= 2 && value.compare(0, 2, "W/") == 0)
						value.erase(0, 2);   // weak ETag
					if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
						value = value.substr(1, value.size() - 2);
					return value;
				}

				bool IsSha256(const std::string& value)
				{
					if (value.size() != 64)
						return false;
					for (char c : value)
					{
						if (!std::isxdigit(static_cast<unsigned char>(c)))
							return false;
					}
					return true;
				}

				// Paths are ASCII in practice; encode anything else (and spaces) anyway.
				std::string EncodePath(const std::string& path)
				{
					static const char digits[] = "0123456789ABCDEF";
					std::string out;
					for (unsigned char c : path)
					{
						if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~')
							out.push_back(char(c));
						else
						{
							out.push_back('%');
							out.push_back(digits[c >> 4]);
							out.push_back(digits[c & 0xF]);
						}
					}
					return out;
				}
			}

			std::string HuggingFaceUrl(const std::string& repo, const std::string& revision, const std::string& path)
			{
				return "https://huggingface.co/" + repo + "/resolve/" + (revision.empty() ? std::string("main") : revision) + "/" + EncodePath(path);
			}

			SHuggingFaceFileInfo QueryHuggingFaceFile(IHttpClient& http, const std::string& repo,
				const std::string& revision, const std::string& path)
			{
				const SHttpResponse response = http.Head(HuggingFaceUrl(repo, revision, path), false);

				SHuggingFaceFileInfo info;
				info.status = response.status;
				info.commit = response.Header("x-repo-commit");

				const std::string linkedSize = response.Header("x-linked-size");
				if (!linkedSize.empty())
					info.size = std::stoull(linkedSize);
				else if (response.hasContentLength)
					info.size = response.contentLength;

				// LFS files: X-Linked-Etag is the SHA-256 of the content. Small git files have a
				// git SHA-1 ETag, which is not a content hash we can check.
				const std::string linkedEtag = StripQuotes(response.Header("x-linked-etag"));
				if (IsSha256(linkedEtag))
					info.sha256 = linkedEtag;
				return info;
			}
		}
	}
}
