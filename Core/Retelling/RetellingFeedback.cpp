#include "RetellingFeedback.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace LanguageTrainer
{
	namespace core
	{
		namespace retelling
		{
			namespace
			{
				enum { MaxItems = 6 };

				std::string Trim(const std::string& text)
				{
					const char* const spaces = " \t\r\n";
					const size_t first = text.find_first_not_of(spaces);
					if (first == std::string::npos)
						return std::string();
					return text.substr(first, text.find_last_not_of(spaces) - first + 1);
				}

				// A line without its markdown and its bullet: "**- Missing:**" -> "Missing:".
				std::string Clean(std::string line)
				{
					line.erase(std::remove(line.begin(), line.end(), '*'), line.end());
					line.erase(std::remove(line.begin(), line.end(), '`'), line.end());
					line = Trim(line);
					size_t start = 0;
					while (start < line.size() && (line[start] == '#' || line[start] == '-' || line[start] == ' '))
						++start;
					if (line.compare(start, 3, "\xE2\x80\xA2") == 0)   // a bullet character
						start += 3;
					// "1." / "2)"
					size_t digits = start;
					while (digits < line.size() && std::isdigit(static_cast<unsigned char>(line[digits])))
						++digits;
					if (digits > start && digits < line.size() && (line[digits] == '.' || line[digits] == ')') && digits + 1 < line.size() && line[digits + 1] == ' ')
						start = digits + 1;
					return Trim(line.substr(start));
				}

				// "none", "None.", "n/a", "-" ...
				bool IsNothing(const std::string& text)
				{
					std::string lower;
					for (char c : text)
					{
						if (std::isalpha(static_cast<unsigned char>(c)))
							lower += char(std::tolower(static_cast<unsigned char>(c)));
					}
					return lower.empty() || lower == "none" || lower == "na" || lower == "nothing" || lower == "noerrors" || lower == "nomistakes";
				}

				// Whether the line opens the section 'name' ("Missing:", "MISSING POINTS:"); 'rest' is what follows the colon.
				bool IsHeading(const std::string& line, const char* name, std::string& rest)
				{
					const size_t colon = line.find(':');
					if (colon == std::string::npos || colon > 30)
						return false;
					std::string head;
					for (size_t i = 0; i < colon; ++i)
						head += char(std::toupper(static_cast<unsigned char>(line[i])));
					if (head.find(name) != 0)
						return false;
					rest = Trim(line.substr(colon + 1));
					return true;
				}

				std::string Cut(const std::string& text)
				{
					if (text.size() <= size_t(FeedbackTextLimit))
						return text;
					size_t end = size_t(FeedbackTextLimit);
					while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
						--end;   // not in the middle of a character
					return text.substr(0, end) + " ...";
				}
			}

			std::vector<llm::SChatMessage> MakeFeedbackPrompt(const std::string& sourceText, const std::string& retelling,
				const common::SLanguageProfile& language)
			{
				const std::string name = language.languageCode == "cs" ? "Czech" : language.languageCode == "en" || language.languageCode.empty()
					? "English" : language.displayName;
				llm::SChatMessage system;
				system.role = llm::EChatRole::System;
				system.content =
					"You are a teacher of " + name + " checking how a learner retold a text aloud. The retelling was written down "
					"automatically from speech, so ignore its punctuation, capital letters and spelling. Compare it with the original "
					"text only: do not use other knowledge. Telling it in other words is good; what matters is whether the content "
					"is there and correct. Write in English, briefly and concretely, addressing the learner as \"you\".\n"
					"Answer in exactly this format and nothing else:\n"
					"SCORE: <a number from 0 to 100: how much of the content of the original the retelling tells correctly>\n"
					"SUMMARY: <one or two sentences>\n"
					"MISSING:\n"
					"- <an important point of the original that was left out>\n"
					"WRONG:\n"
					"- <a fact told differently: you said ...; the text says ...>\n"
					"LANGUAGE:\n"
					"- <a mistake of grammar or word choice: what was said -> a better way>\n"
					"Give at most four items under each heading, the most important first. Write \"none\" under a heading that has nothing.";
				llm::SChatMessage user;
				user.role = llm::EChatRole::User;
				user.content = "ORIGINAL TEXT:\n" + Cut(Trim(sourceText)) + "\n\nRETELLING:\n" + Cut(Trim(retelling));
				return { system, user };
			}

			SRetellingFeedback ParseFeedback(const std::string& answer)
			{
				SRetellingFeedback feedback;
				feedback.raw = answer;
				std::vector<std::string>* list = nullptr;   // the section being read
				bool inSummary = false;

				size_t pos = 0;
				while (pos <= answer.size())
				{
					size_t end = answer.find('\n', pos);
					if (end == std::string::npos)
						end = answer.size();
					const std::string line = Clean(answer.substr(pos, end - pos));
					pos = end + 1;
					if (line.empty())
						continue;

					std::string rest;
					if (IsHeading(line, "SCORE", rest))
					{
						list = nullptr;
						inSummary = false;
						const size_t digit = rest.find_first_of("0123456789");
						if (digit != std::string::npos)
							feedback.score = (std::max)(0, (std::min)(100, std::atoi(rest.c_str() + digit)));
						continue;
					}
					if (IsHeading(line, "SUMMARY", rest))
					{
						list = nullptr;
						inSummary = true;
						feedback.summary = rest;
						continue;
					}
					std::vector<std::string>* section = IsHeading(line, "MISSING", rest) ? &feedback.missing
						: IsHeading(line, "WRONG", rest) ? &feedback.wrong
						: IsHeading(line, "LANGUAGE", rest) ? &feedback.language : nullptr;
					if (section != nullptr)
					{
						list = section;
						inSummary = false;
						if (!IsNothing(rest) && list->size() < size_t(MaxItems))
							list->push_back(rest);
						continue;
					}
					if (list != nullptr)
					{
						if (!IsNothing(line) && list->size() < size_t(MaxItems))
							list->push_back(line);
					}
					else if (inSummary)
						feedback.summary += (feedback.summary.empty() ? "" : " ") + line;
				}
				if (IsNothing(feedback.summary))
					feedback.summary.clear();
				return feedback;
			}

			SRetellingFeedback WriteFeedback(llm::ILanguageModel& model, const std::string& sourceText, const std::string& retelling,
				const common::SLanguageProfile& language, common::IProgressListener* progress, const common::ICancelToken* cancel)
			{
				llm::SGenerationParams params;
				if (progress != nullptr)
					params.progress = [progress](uint32_t done, uint32_t total) { progress->OnProgress("Writing feedback", done, total); };
				params.temperature = 0.2f;   // the same retelling should get about the same judgement
				params.topP = 0.9f;
				params.maxTokens = 350;      // the format asked for fits; every token is time on a CPU
				params.disableThinking = true;
				const std::string answer = model.Complete(MakeFeedbackPrompt(sourceText, retelling, language), params, cancel);
				if (common::IsCancelled(cancel))
					return SRetellingFeedback();
				const SRetellingFeedback feedback = ParseFeedback(answer);
				if (feedback.IsEmpty())
					throw CommonLib::CExcBase("The language model gave no usable feedback");
				return feedback;
			}
		}
	}
}
