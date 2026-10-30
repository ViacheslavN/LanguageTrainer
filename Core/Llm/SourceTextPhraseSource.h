#pragma once

#include "PhraseSource.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace llm
		{
			// Practice phrases without a language model (reference phrase_source.py, the "off"
			// LLM backend): the source text's own sentences, verbatim and in order, wrapping
			// around at the end. Editing the text restarts from its first sentence. The phrase
			// length is ignored (a sentence is never cut into a fragment). Returns an empty
			// string when the text has no sentences. Thread-safe.
			IPhraseSourcePtr CreateSourceTextPhraseSource();
		}
	}
}
