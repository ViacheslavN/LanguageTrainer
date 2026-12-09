#pragma once

#include "Core/Common/Cancel.h"
#include "Core/Common/Language.h"
#include "Core/Common/Progress.h"
#include "Core/Llm/LanguageModel.h"

#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace retelling
		{
			// A language model's written judgement of a retelling. Unlike the key-word measure
			// it understands a paraphrase and notices a changed fact, but it is a model's
			// opinion: it can be wrong, and differs a little from run to run.
			struct SRetellingFeedback
			{
				int score = -1;                       // 0..100: how much of the content was told correctly; -1: not given
				std::string summary;                  // a sentence or two for the learner
				std::vector<std::string> missing;     // important points that were left out
				std::vector<std::string> wrong;       // facts told differently from the text
				std::vector<std::string> language;    // grammar and word choice: "wrong -> better"
				std::string raw;                      // the model's answer as it was

				bool IsEmpty() const { return score < 0 && summary.empty() && missing.empty() && wrong.empty() && language.empty(); }
			};

			// The texts are cut to this many characters each (the model's context is small).
			enum { FeedbackTextLimit = 5000 };

			// What the model is asked: a system and a user message.
			std::vector<llm::SChatMessage> MakeFeedbackPrompt(const std::string& sourceText, const std::string& retelling,
				const common::SLanguageProfile& language);

			// Reads the model's answer (SCORE / SUMMARY / MISSING / WRONG / LANGUAGE sections),
			// tolerant of markdown, other bullets and missing sections.
			SRetellingFeedback ParseFeedback(const std::string& answer);

			// Asks the model (tens of seconds on a CPU). Returns an empty feedback when cancelled.
			// 'progress' gets how far the model is: reading the texts is the first part, writing
			// the answer the rest (an answer shorter than the most allowed ends early).
			// Throws CommonLib::CExcBase when the model fails or answers nothing usable.
			SRetellingFeedback WriteFeedback(llm::ILanguageModel& model, const std::string& sourceText, const std::string& retelling,
				const common::SLanguageProfile& language, common::IProgressListener* progress, const common::ICancelToken* cancel);
		}
	}
}
