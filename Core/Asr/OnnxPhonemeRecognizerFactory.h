#pragma once

#include "PhonemeRecognizer.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace asr
		{
			// Recognizers on ONNX Runtime (COnnxPhonemeRecognizer).
			IPhonemeRecognizerFactoryPtr CreateOnnxPhonemeRecognizerFactory();
		}
	}
}
