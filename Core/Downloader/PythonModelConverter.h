#pragma once

#include "ModelConverter.h"

#include <mutex>
#include <utility>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			struct SPythonConverterConfig
			{
				std::string name = "wav2vec2-onnx";     // the converter name catalogue entries refer to
				std::string python;                     // python executable (a venv's python.exe), or "python" from PATH
				std::string script;                     // e.g. tools/export_wav2vec2.py
				std::vector<std::string> extraArguments;
				// Modules the script imports; IsAvailable() checks them before a long download.
				std::vector<std::string> requiredModules{ "torch", "transformers", "onnx", "onnxruntime" };
				std::vector<std::pair<std::string, std::string>> environment;
			};

			// Runs a Python export script as a child process:
			//   <python> -u <script> --model <sourceDir> --out <outputDir> --name <modelName> <extraArguments>
			// The script's output is forwarded line by line as progress. Offline flags are set
			// (HF_HUB_OFFLINE, TRANSFORMERS_OFFLINE) so it only uses the downloaded files.
			class CPythonModelConverter final : public IModelConverter
			{
			public:
				explicit CPythonModelConverter(const SPythonConverterConfig& config);

				std::string GetName() const override { return m_config.name; }
				bool IsAvailable(std::string& reason) override;
				bool Convert(const std::string& sourceDir, const std::string& outputDir, const std::string& modelName,
					common::IProgressListener* progress, const common::ICancelToken* cancel) override;

			private:
				std::vector<std::pair<std::string, std::string>> Environment() const;

			private:
				SPythonConverterConfig m_config;
				std::mutex m_mutex;
				bool m_checked = false;
				bool m_available = false;
				std::string m_reason;
			};
		}
	}
}
