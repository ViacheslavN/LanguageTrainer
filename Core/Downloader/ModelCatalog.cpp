#include "ModelCatalog.h"
#include "HuggingFace.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			std::vector<models::SModelFile> MakeHuggingFaceFiles(const std::string& repo, const std::string& revision,
				const std::vector<SHuggingFaceFile>& files)
			{
				std::vector<models::SModelFile> result;
				for (const SHuggingFaceFile& file : files)
				{
					models::SModelFile entry;
					entry.url = HuggingFaceUrl(repo, revision, file.path);
					entry.relativePath = file.path;
					entry.size = file.size;
					entry.sha256 = file.sha256;
					result.push_back(entry);
				}
				return result;
			}

			namespace
			{
				// BEGIN READY ONNX wav2vec2-phoneme (written by tools/publish_model.py --write-catalog)
				// The export of tools/export_wav2vec2.py uploaded to a Hugging Face repository.
				// While ReadyRepo is empty, the model is converted locally (needs Python).
				const char* const ReadyRepo = "";
				const char* const ReadyRevision = "";
				const std::vector<SHuggingFaceFile> ReadyFiles = {
				};
				// END READY ONNX wav2vec2-phoneme
			}

			std::vector<models::SModelInfo> GetDefaultCatalog()
			{
				std::vector<models::SModelInfo> catalog;

				// The phoneme recognizer. Upstream publishes PyTorch weights only: the ready ONNX
				// files come from our own repository (ReadyRepo above); without it the originals
				// are converted with tools/export_wav2vec2.py.
				// Sizes and SHA-256 of commit 2c733782 (checked against a downloaded copy).
				{
					models::SModelInfo info;
					info.id = "wav2vec2-phoneme";
					info.displayName = "wav2vec2 phoneme recognizer";
					info.usage = "asr";
					info.requirement = models::EModelRequirement::Required;
					info.installedFiles = { "model.onnx", "vocab.json", "model.json" };
					if (ReadyRepo[0] != '\0' && !ReadyFiles.empty())
						info.files = MakeHuggingFaceFiles(ReadyRepo, ReadyRevision, ReadyFiles);

					info.conversion.converter = "wav2vec2-onnx";
					info.conversion.sourceName = "facebook/wav2vec2-xlsr-53-espeak-cv-ft";
					info.conversion.sourceFiles = MakeHuggingFaceFiles("facebook/wav2vec2-xlsr-53-espeak-cv-ft",
						"2c733782da5604684829819a5eb744c193fe9398",
						{
							{ "config.json", 1856, "4609fb49b7e1d28aecb2840da1926c40bd915bc6f1120a940afacf7159bbfb13" },
							{ "preprocessor_config.json", 212, "a2254a5b58f72cd4de3632f8eee64f3f098b7c1402128d2f419e7d00ae13e335" },
							{ "special_tokens_map.json", 85, "bb7068de1150661a10b55f9e4b12a0e77af8bf91f5e45e1b58afaf1d0e17f675" },
							{ "tokenizer_config.json", 412, "d663833dacef7d29f563e23029d448fe41415dbe5e8e6d5a98b598a5258c18d8" },
							{ "vocab.json", 4637, "d732ab2456c0c017930001dc9af0b41b3b93d25b2eb9740bf9d925508d7d87d0" },
							{ "pytorch_model.bin", 1263535127, "04366b6c8d24099ef313cf02f0e58d26f5dddfda16edbfc8eb2c713d94a9f551" },
						});
					catalog.push_back(info);
				}

				// Kokoro-82M v1.0 text-to-speech (Apache-2.0), the ONNX export of onnx-community:
				// the full-precision model, config.json and the 18 English voices the app offers.
				// Pinned to commit 1939ad2a (tools/download_kokoro.bat writes the same files and pins).
				{
					models::SModelInfo info;
					info.id = "kokoro-en";
					info.displayName = "Kokoro text-to-speech (English)";
					info.usage = "tts";
					info.requirement = models::EModelRequirement::Optional;
					info.files = MakeHuggingFaceFiles("onnx-community/Kokoro-82M-v1.0-ONNX",
						"1939ad2a8e416c0acfeecc08a694d14ef25f2231",
						{
							{ "onnx/model.onnx", 325532232, "8fbea51ea711f2af382e88c833d9e288c6dc82ce5e98421ea61c058ce21a34cb" },
							{ "config.json", 44, "df34b4f930b23447cd4dc410fabfb42eb3f24e803e6c3f97d618fb359380a36f" },
							{ "voices/af_heart.bin", 522240, "d583ccff3cdca2f7fae535cb998ac07e9fcb90f09737b9a41fa2734ec44a8f0b" },
							{ "voices/af_bella.bin", 522240, "f69d836209b78eb8c66e75e3cda491e26ea838a3674257e9d4e5703cbaf55c8b" },
							{ "voices/af_nicole.bin", 522240, "cd2191ab31b914ed7b318416b0e4440fdf392ddad9106a060819aa600a64f59a" },
							{ "voices/af_sarah.bin", 522240, "4409fbc125afabacc615d94db5398d847006a737b0247d6892b7a9a0007a2f0a" },
							{ "voices/af_sky.bin", 522240, "4435255c9744f3f31659e0d714ab7689bf65d9e77ec1cce060f083912614f0b9" },
							{ "voices/am_adam.bin", 522240, "162b035ed91cfc48b6046982184c645f72edcdd1b82843347f605d7bf7b15716" },
							{ "voices/am_michael.bin", 522240, "1d1f21dd8da39c30705cd4c75d039d265e9bc4a2a93ed09bc9e1b1225eb95ba1" },
							{ "voices/am_echo.bin", 522240, "3968b92c3c4cd1c4416dbded36c13eaa388a90d5788d02a13e4d781f5f8cf3c3" },
							{ "voices/am_eric.bin", 522240, "e8b5be17edd1e3636901ce7598baafe2dc8dd8ff707a0c23bf9e461add7e2832" },
							{ "voices/am_liam.bin", 522240, "52403be32fd047c6a44517cb0bcd6b134f2a18baa73e70ef41651e0eab921ade" },
							{ "voices/bf_emma.bin", 522240, "669fe0647f9dd04fcab92f1439a40eeb4c8b4ab1f82e4996fe3d918ce4a63b73" },
							{ "voices/bf_alice.bin", 522240, "08afa6ba24da61ea5e8efa139e5aadc938d83f0a6da5a900adaf763ac1da5573" },
							{ "voices/bf_isabella.bin", 522240, "3754352c4aaa46d17f27654ab7518d65b62ad6163a0f55a5f4330c2da2c4e94f" },
							{ "voices/bf_lily.bin", 522240, "5e0ee32ebe64a467124976b14e69590746f1c4ce41a12b587a50c862edfea335" },
							{ "voices/bm_george.bin", 522240, "c4b235a4c1f2cd3b939fed08b899ce9385638b763f7b73a59616c4fc9bd6c9bc" },
							{ "voices/bm_daniel.bin", 522240, "6b3194bbceffb746733cbc22c8f593dd44e401a71d53895a2dca891bc595a1e8" },
							{ "voices/bm_fable.bin", 522240, "f889083196807b4adb15e9204252165f503b8d33d3982e681c52443c49d798f1" },
							{ "voices/bm_lewis.bin", 522240, "b8f671cef828c30e66fdf0b0756a76bba58f6bb3398cbbf27058642acbcedb97" },
						});
					catalog.push_back(info);
				}

				// Whisper base.en in whisper.cpp's ggml format (MIT): speech to text for the Retelling
				// exercise, English only. Pinned to commit 98aa99a0 of ggerganov/whisper.cpp.
				{
					models::SModelInfo info;
					info.id = "whisper-base-en";
					info.displayName = "Whisper base speech to text (English)";
					info.usage = "stt";
					info.requirement = models::EModelRequirement::Optional;
					info.files = MakeHuggingFaceFiles("ggerganov/whisper.cpp",
						"98aa99a0a9db05ae2342309f5096248665f7cba3",
						{
							{ "ggml-base.en.bin", 147964211, "a03779c86df3323075f5e796cb2ce5029f00ec8869eee3fdfb897afe36c6d002" },
						});
					catalog.push_back(info);
				}

				// Qwen3 4B, 4-bit (Apache 2.0), in llama.cpp's GGUF format: the language model that
				// writes feedback on a retelling. Pinned to commit 2f3b082b of ggml-org/Qwen3-4B-GGUF.
				{
					models::SModelInfo info;
					info.id = "qwen3-4b";
					info.displayName = "Qwen3 4B language model";
					info.usage = "llm";
					info.requirement = models::EModelRequirement::Optional;
					info.files = MakeHuggingFaceFiles("ggml-org/Qwen3-4B-GGUF",
						"2f3b082b1356a6123f7ed71e65aea340da25d53c",
						{
							{ "Qwen3-4B-Q4_K_M.gguf", 2497280640ull, "ab27b9bfa375a178d6cba48f3ad892b94b7739659dcc7aae8058ce0ffed6b328" },
						});
					catalog.push_back(info);
				}

				return catalog;
			}

			bool SetReadySource(std::vector<models::SModelInfo>& catalog, const std::string& id,
				const std::vector<models::SModelFile>& files)
			{
				for (models::SModelInfo& info : catalog)
				{
					if (info.id == id)
					{
						info.files = files;
						return true;
					}
				}
				return false;
			}
		}
	}
}
