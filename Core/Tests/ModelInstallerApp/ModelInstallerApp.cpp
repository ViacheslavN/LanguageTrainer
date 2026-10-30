// Installs the catalogue's models into a folder: ready ONNX files when the catalogue has
// them, otherwise the original files from Hugging Face converted with Python.
//
//   ModelInstallerApp <models folder> [options] [model ids...]
//     --python <python>     Python with torch, transformers, onnx, onnxruntime (for converting)
//     --script <path>       the export script (default: tools/export_wav2vec2.py of this source tree)
//     --seed <folder>       folder that may already hold some files (a Hugging Face cache snapshot)
//     --token <token>       Hugging Face token, for gated repositories
//     --list                only show the catalogue, what is installed and how it would be installed
//
// Ctrl+C cancels; running it again resumes the download.

#include "Core/Downloader/LocalModelStore.h"
#include "Core/Downloader/ModelCatalog.h"
#include "Core/Downloader/PythonModelConverter.h"

#include "CommonLib/CommonLib.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace LanguageTrainer::core;

namespace
{
	common::CCancelFlag g_cancel;

#ifdef _WIN32
	BOOL WINAPI OnConsoleCtrl(DWORD type)
	{
		if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT)
		{
			g_cancel.Cancel();
			return TRUE;
		}
		return FALSE;
	}
#else
	void OnSignal(int)
	{
		g_cancel.Cancel();
	}
#endif

	std::string Megabytes(uint64_t bytes)
	{
		char text[32];
		std::snprintf(text, sizeof(text), "%.1f MB", double(bytes) / 1e6);
		return text;
	}

	class CConsoleProgress final : public common::IProgressListener
	{
	public:
		void OnProgress(const std::string& stage, uint64_t done, uint64_t total) override
		{
			const auto now = std::chrono::steady_clock::now();
			if (total == 0)
			{
				// converter output: one line each
				std::printf("\r%-100s\r  %s\n", "", stage.c_str());
				std::fflush(stdout);
				return;
			}
			if (stage == m_stage && done < total && now - m_last < std::chrono::milliseconds(250))
				return;
			if (stage != m_stage)
			{
				m_stageStart = now;
				m_stageStartBytes = done;
			}
			const double seconds = std::chrono::duration<double>(now - m_stageStart).count();
			const double rate = seconds > 0.5 ? double(done - m_stageStartBytes) / seconds : 0.0;
			std::printf("\r  %-50.50s %5.1f%%  %s of %s  %s/s   ", stage.c_str(), 100.0 * double(done) / double(total),
				Megabytes(done).c_str(), Megabytes(total).c_str(), Megabytes(uint64_t(rate)).c_str());
			if (done >= total)
				std::printf("\n");
			std::fflush(stdout);
			m_stage = stage;
			m_last = now;
		}

	private:
		std::string m_stage;
		std::chrono::steady_clock::time_point m_last;
		std::chrono::steady_clock::time_point m_stageStart;
		uint64_t m_stageStartBytes = 0;
	};

	const char* RouteName(models::EInstallRoute route)
	{
		switch (route)
		{
		case models::EInstallRoute::Download:
			return "download the ready files";
		case models::EInstallRoute::Convert:
			return "download the originals and convert";
		default:
			return "not installable";
		}
	}
}

int main(int argc, char* argv[])
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: ModelInstallerApp <models folder> [--python <python>] [--script <path>] [--seed <folder>] [--token <t>] [--list] [ids...]\n");
		return 2;
	}

#ifdef _WIN32
	::SetConsoleOutputCP(CP_UTF8);
	::SetConsoleCtrlHandler(OnConsoleCtrl, TRUE);
#else
	std::signal(SIGINT, OnSignal);
#endif

	downloader::SModelStoreConfig config;
	config.root = argv[1];
	config.catalog = downloader::GetDefaultCatalog();

	downloader::SPythonConverterConfig python;
	python.python = "python";
#ifdef LANGUAGETRAINER_TOOLS_DIR
	python.script = std::string(LANGUAGETRAINER_TOOLS_DIR) + "/export_wav2vec2.py";
#endif
	downloader::SHttpClientConfig http;
	bool listOnly = false;
	std::vector<std::string> ids;

	for (int i = 2; i < argc; ++i)
	{
		const std::string arg = argv[i];
		const bool hasValue = i + 1 < argc;
		if (arg == "--python" && hasValue)
			python.python = argv[++i];
		else if (arg == "--script" && hasValue)
			python.script = argv[++i];
		else if (arg == "--seed" && hasValue)
			config.seedDirectories.push_back(argv[++i]);
		else if (arg == "--token" && hasValue)
			http.bearerToken = argv[++i];
		else if (arg == "--list")
			listOnly = true;
		else
			ids.push_back(arg);
	}

	try
	{
		config.http = downloader::CreateHttpClient(http);
		config.converters.push_back(std::make_shared<downloader::CPythonModelConverter>(python));
		models::IModelStorePtr store = downloader::CreateLocalModelStore(config);

		if (ids.empty())
		{
			for (const models::SModelInfo& info : store->GetCatalog())
				ids.push_back(info.id);
		}

		std::printf("Models folder: %s\n", store->GetRoot().c_str());
		for (const std::string& id : ids)
		{
			const bool installed = store->IsInstalled(id);
			std::string reason;
			const models::EInstallRoute route = installed ? models::EInstallRoute::Download : store->GetInstallRoute(id, reason);
			uint64_t size = 0;
			for (const models::SModelInfo& info : store->GetCatalog())
			{
				if (info.id == id)
					size = info.TotalSize();
			}
			if (installed)
				std::printf("  %-20s installed in %s\n", id.c_str(), store->GetPath(id).c_str());
			else
				std::printf("  %-20s %s (%s)%s%s\n", id.c_str(), RouteName(route), Megabytes(size).c_str(),
					reason.empty() ? "" : "\n                       ", reason.c_str());
		}
		if (listOnly)
			return 0;

		CConsoleProgress progress;
		const auto started = std::chrono::steady_clock::now();
		if (!store->Install(ids, &progress, &g_cancel))
		{
			std::printf("\nCancelled. Run again to resume.\n");
			return 1;
		}
		std::printf("Done in %.0f s.\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
		for (const std::string& id : ids)
			std::printf("  %-20s %s\n", id.c_str(), store->IsInstalled(id) ? store->GetPath(id).c_str() : "NOT installed");
		return 0;
	}
	catch (const std::exception& exc)
	{
		std::fprintf(stderr, "\nerror: %s\n", exc.what());
		return 1;
	}
}
