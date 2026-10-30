#include "PythonModelConverter.h"
#include "ProcessRunner.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <filesystem>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace
			{
				std::string JoinTail(const std::vector<std::string>& lines, size_t count)
				{
					std::string text;
					const size_t first = lines.size() > count ? lines.size() - count : 0;
					for (size_t i = first; i < lines.size(); ++i)
						text += "\n  " + lines[i];
					return text;
				}
			}

			CPythonModelConverter::CPythonModelConverter(const SPythonConverterConfig& config)
				: m_config(config)
			{
			}

			std::vector<std::pair<std::string, std::string>> CPythonModelConverter::Environment() const
			{
				std::vector<std::pair<std::string, std::string>> environment{
					{ "PYTHONIOENCODING", "utf-8" },
					{ "PYTHONUNBUFFERED", "1" },
					{ "HF_HUB_OFFLINE", "1" },
					{ "TRANSFORMERS_OFFLINE", "1" },
					{ "HF_HUB_DISABLE_TELEMETRY", "1" }
				};
				environment.insert(environment.end(), m_config.environment.begin(), m_config.environment.end());
				return environment;
			}

			bool CPythonModelConverter::IsAvailable(std::string& reason)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!m_checked)
				{
					m_checked = true;
					m_available = false;
					std::error_code ec;
					if (m_config.python.empty())
						m_reason = "no Python is configured for converting models";
					else if (!std::filesystem::is_regular_file(std::filesystem::u8path(m_config.script), ec))
						m_reason = "the conversion script '" + m_config.script + "' does not exist";
					else
					{
						// One quick run that imports what the script needs.
						std::string code = "import importlib.util, sys\nmissing = [m for m in [";
						for (size_t i = 0; i < m_config.requiredModules.size(); ++i)
							code += (i ? ", '" : "'") + m_config.requiredModules[i] + "'";
						code += "] if importlib.util.find_spec(m) is None]\nprint('missing: ' + ' '.join(missing) if missing else 'ok')\nsys.exit(1 if missing else 0)\n";

						SProcessOptions options;
						options.executable = m_config.python;
						options.arguments = { "-c", code };
						options.environment = Environment();
						try
						{
							const SProcessResult result = RunProcess(options, nullptr, nullptr);
							if (result.exitCode == 0)
								m_available = true;
							else
							{
								const std::string last = result.lastLines.empty() ? std::string() : result.lastLines.back();
								m_reason = last.compare(0, 9, "missing: ") == 0
									? "Python '" + m_config.python + "' lacks " + last.substr(9) + " (pip install them to convert models)"
									: "Python '" + m_config.python + "' failed:" + JoinTail(result.lastLines, 5);
							}
						}
						catch (const std::exception& exc)
						{
							m_reason = std::string("cannot run Python: ") + exc.what();
						}
					}
				}
				reason = m_reason;
				return m_available;
			}

			bool CPythonModelConverter::Convert(const std::string& sourceDir, const std::string& outputDir, const std::string& modelName,
				common::IProgressListener* progress, const common::ICancelToken* cancel)
			{
				std::string reason;
				if (!IsAvailable(reason))
					throw CommonLib::CExcBase("Model conversion is not available: {0}", reason);

				std::error_code ec;
				std::filesystem::create_directories(std::filesystem::u8path(outputDir), ec);

				SProcessOptions options;
				options.executable = m_config.python;
				options.arguments = { "-u", m_config.script, "--model", sourceDir, "--out", outputDir };
				if (!modelName.empty())
				{
					options.arguments.push_back("--name");
					options.arguments.push_back(modelName);
				}
				options.arguments.insert(options.arguments.end(), m_config.extraArguments.begin(), m_config.extraArguments.end());
				options.environment = Environment();

				const std::string stage = "Converting (" + m_config.name + ")";
				if (progress)
					progress->OnProgress(stage, 0, 0);
				const SProcessResult result = RunProcess(options, [&](const std::string& line)
				{
					if (progress)
						progress->OnProgress(stage + ": " + line, 0, 0);
				}, cancel);

				if (result.cancelled)
					return false;
				if (result.exitCode != 0)
					throw CommonLib::CExcBase("Model conversion ({0}) failed with exit code {1}:{2}", m_config.name, result.exitCode,
						JoinTail(result.lastLines, 12));
				return true;
			}
		}
	}
}
