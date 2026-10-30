#include "LocalModelStore.h"
#include "FileDownloader.h"
#include "Sha256.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include "nlohmann/json.hpp"

#include <filesystem>
#include <fstream>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace
			{
				namespace fs = std::filesystem;
				using models::SModelInfo;
				using models::SModelFile;
				using models::EInstallRoute;

				const char* const ManifestName = ".installed.json";
				const char* const SourceDirName = ".source";
				const char* const ConvertDirName = ".convert";

				std::vector<std::string> InstalledFiles(const SModelInfo& info)
				{
					if (!info.installedFiles.empty())
						return info.installedFiles;
					std::vector<std::string> paths;
					for (const SModelFile& file : info.files)
						paths.push_back(file.relativePath);
					return paths;
				}

				uint64_t FileSize(const fs::path& path)
				{
					std::error_code ec;
					const uintmax_t size = fs::file_size(path, ec);
					return ec ? uint64_t(-1) : uint64_t(size);
				}

				class CLocalModelStore final : public models::IModelStore
				{
				public:
					explicit CLocalModelStore(const SModelStoreConfig& config)
						: m_config(config)
					{
						if (m_config.root.empty())
							throw CommonLib::CExcBase("ModelStore: no root directory");
						if (!m_config.http)
							m_config.http = CreateHttpClient();
					}

					std::vector<SModelInfo> GetCatalog() const override { return m_config.catalog; }
					std::string GetRoot() const override { return m_config.root; }

					std::string GetPath(const std::string& id) const override
					{
						return (fs::u8path(m_config.root) / fs::u8path(id)).u8string();
					}

					bool IsInstalled(const std::string& id) const override
					{
						const SModelInfo* info = Find(id);
						if (info == nullptr)
							return false;
						const fs::path dir = fs::u8path(GetPath(id));
						try
						{
							std::ifstream stream(dir / ManifestName, std::ios::binary);
							if (!stream)
								return false;
							const nlohmann::json manifest = nlohmann::json::parse(stream);
							const nlohmann::json& files = manifest.at("files");
							if (!files.is_array() || files.empty())
								return false;
							for (const nlohmann::json& file : files)
							{
								if (FileSize(dir / fs::u8path(file.at("path").get<std::string>())) != file.at("size").get<uint64_t>())
									return false;
							}
							// The catalogue may list files the manifest predates.
							for (const std::string& path : InstalledFiles(*info))
							{
								if (FileSize(dir / fs::u8path(path)) == uint64_t(-1))
									return false;
							}
							return true;
						}
						catch (const std::exception&)
						{
							return false;   // unreadable manifest: reinstall
						}
					}

					EInstallRoute GetInstallRoute(const std::string& id, std::string& reason) override
					{
						reason.clear();
						const SModelInfo* info = Find(id);
						if (info == nullptr)
						{
							reason = "'" + id + "' is not in the model catalogue";
							return EInstallRoute::None;
						}
						if (!info->files.empty())
							return EInstallRoute::Download;
						if (!info->conversion.IsDefined())
						{
							reason = "'" + id + "' has neither ready files nor a conversion recipe";
							return EInstallRoute::None;
						}
						IModelConverterPtr converter = FindConverter(info->conversion.converter);
						if (!converter)
						{
							reason = "no converter '" + info->conversion.converter + "' is configured to build " + info->displayName;
							return EInstallRoute::None;
						}
						std::string why;
						if (!converter->IsAvailable(why))
						{
							reason = "cannot build " + info->displayName + " from " + info->conversion.sourceName + ": " + why;
							return EInstallRoute::None;
						}
						return EInstallRoute::Convert;
					}

					bool Install(const std::vector<std::string>& ids, common::IProgressListener* progress, const common::ICancelToken* cancel) override
					{
						for (const std::string& id : ids)
						{
							if (common::IsCancelled(cancel))
								return false;
							if (IsInstalled(id))
								continue;
							if (!InstallOne(id, progress, cancel))
								return false;
						}
						return true;
					}

				private:
					const SModelInfo* Find(const std::string& id) const
					{
						for (const SModelInfo& info : m_config.catalog)
						{
							if (info.id == id)
								return &info;
						}
						return nullptr;
					}

					IModelConverterPtr FindConverter(const std::string& name) const
					{
						for (const IModelConverterPtr& converter : m_config.converters)
						{
							if (converter && converter->GetName() == name)
								return converter;
						}
						return nullptr;
					}

					// Downloads 'files' into 'dir'. Returns false when cancelled.
					bool DownloadFiles(const SModelInfo& info, const std::vector<SModelFile>& files, const fs::path& dir,
						common::IProgressListener* progress, const common::ICancelToken* cancel)
					{
						uint64_t total = 0;
						for (const SModelFile& file : files)
							total += file.size;

						CFileDownloader downloader(m_config.http, m_config.downloadAttempts);
						uint64_t offset = 0;
						for (const SModelFile& file : files)
						{
							const std::string stage = info.displayName + ": " + file.relativePath;
							const fs::path destination = dir / fs::u8path(file.relativePath);
							if (CopyFromSeed(file, destination))
							{
								offset += file.size;
								if (progress)
									progress->OnProgress(stage + " (local copy)", offset, total);
								continue;
							}
							if (common::IsCancelled(cancel))
								return false;
							SDownloadItem item;
							item.url = file.url;
							item.path = (dir / fs::u8path(file.relativePath)).u8string();
							item.size = file.size;
							item.sha256 = file.sha256;

							const uint64_t before = offset;
							const bool done = downloader.Download(item, [&](uint64_t got, uint64_t)
							{
								if (progress)
									progress->OnProgress(stage, before + got, total);
							}, cancel);
							if (!done)
								return false;
							offset += file.size > 0 ? file.size : FileSize(fs::u8path(item.path));
						}
						return true;
					}

					// A verified copy from one of the seed folders. Returns false when none has it.
					bool CopyFromSeed(const SModelFile& file, const fs::path& destination) const
					{
						if (file.sha256.empty() || file.size == 0)
							return false;
						std::error_code ec;
						if (FileSize(destination) == file.size && CSha256::OfFile(destination.u8string()) == file.sha256)
							return true;   // already there (an earlier copy or download)
						for (const std::string& seed : m_config.seedDirectories)
						{
							const fs::path candidate = fs::u8path(seed) / fs::u8path(file.relativePath);
							if (FileSize(candidate) != file.size || CSha256::OfFile(candidate.u8string()) != file.sha256)
								continue;
							if (destination.has_parent_path())
								fs::create_directories(destination.parent_path(), ec);
							fs::path temp = destination;
							temp += ".part";
							fs::copy_file(candidate, temp, fs::copy_options::overwrite_existing, ec);
							if (ec || FileSize(temp) != file.size)
							{
								fs::remove(temp, ec);
								continue;
							}
							fs::remove(destination, ec);
							fs::rename(temp, destination, ec);
							if (!ec)
								return true;
						}
						return false;
					}

					void WriteManifest(const SModelInfo& info, const fs::path& dir, EInstallRoute route)
					{
						nlohmann::json files = nlohmann::json::array();
						for (const std::string& path : InstalledFiles(info))
						{
							const uint64_t size = FileSize(dir / fs::u8path(path));
							if (size == uint64_t(-1))
								throw CommonLib::CExcBase("ModelStore: '{0}' is missing '{1}' after installing", info.id, path);
							files.push_back({ { "path", path }, { "size", size } });
						}
						nlohmann::json manifest = {
							{ "id", info.id },
							{ "route", route == EInstallRoute::Download ? "download" : "convert" },
							{ "files", files }
						};
						if (route == EInstallRoute::Convert)
						{
							manifest["converter"] = info.conversion.converter;
							manifest["source"] = info.conversion.sourceName;
							nlohmann::json sources = nlohmann::json::array();
							for (const SModelFile& file : info.conversion.sourceFiles)
								sources.push_back({ { "url", file.url }, { "sha256", file.sha256 } });
							manifest["sourceFiles"] = sources;
						}

						const fs::path temp = dir / (std::string(ManifestName) + ".tmp");
						{
							std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
							stream << manifest.dump(1);
							if (!stream)
								throw CommonLib::CExcBase("ModelStore: cannot write the manifest of '{0}'", info.id);
						}
						std::error_code ec;
						fs::rename(temp, dir / ManifestName, ec);
						if (ec)
							throw CommonLib::CExcBase("ModelStore: cannot write the manifest of '{0}': {1}", info.id, ec.message());
					}

					bool InstallOne(const std::string& id, common::IProgressListener* progress, const common::ICancelToken* cancel)
					{
						const SModelInfo* info = Find(id);
						std::string reason;
						const EInstallRoute route = GetInstallRoute(id, reason);
						if (route == EInstallRoute::None)
							throw CommonLib::CExcBase("ModelStore: cannot install '{0}': {1}", id, reason);

						const fs::path dir = fs::u8path(GetPath(id));
						std::error_code ec;
						fs::create_directories(dir, ec);
						fs::remove(dir / ManifestName, ec);   // not installed until rewritten

						if (route == EInstallRoute::Download)
						{
							if (!DownloadFiles(*info, info->files, dir, progress, cancel))
								return false;
							WriteManifest(*info, dir, route);
							return true;
						}

						// Convert: originals into .source (kept across cancels and failures, so a
						// retry does not download 1 GB again), converter output into .convert.
						const fs::path sourceDir = dir / SourceDirName;
						const fs::path convertDir = dir / ConvertDirName;
						if (!DownloadFiles(*info, info->conversion.sourceFiles, sourceDir, progress, cancel))
							return false;

						fs::remove_all(convertDir, ec);
						IModelConverterPtr converter = FindConverter(info->conversion.converter);
						if (!converter->Convert(sourceDir.u8string(), convertDir.u8string(), info->conversion.sourceName, progress, cancel))
							return false;

						for (const std::string& path : InstalledFiles(*info))
						{
							const fs::path from = convertDir / fs::u8path(path);
							if (FileSize(from) == uint64_t(-1))
								throw CommonLib::CExcBase("ModelStore: the converter '{0}' did not produce '{1}'", info->conversion.converter, path);
							const fs::path to = dir / fs::u8path(path);
							if (to.has_parent_path())
								fs::create_directories(to.parent_path(), ec);
							fs::remove(to, ec);
							fs::rename(from, to, ec);
							if (ec)
								throw CommonLib::CExcBase("ModelStore: cannot move '{0}' into place: {1}", path, ec.message());
						}
						WriteManifest(*info, dir, route);

						// Done: the originals and leftovers are no longer needed.
						fs::remove_all(convertDir, ec);
						fs::remove_all(sourceDir, ec);
						if (progress)
							progress->OnProgress(info->displayName + ": installed", 1, 1);
						return true;
					}

				private:
					SModelStoreConfig m_config;
				};
			}

			models::IModelStorePtr CreateLocalModelStore(const SModelStoreConfig& config)
			{
				return std::make_shared<CLocalModelStore>(config);
			}
		}
	}
}
