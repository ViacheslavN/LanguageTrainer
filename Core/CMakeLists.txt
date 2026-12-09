cmake_minimum_required(VERSION 3.17)

# Core: the cross-platform engine of LanguageTrainer. One library per module folder;
# CoreLib is the umbrella target that frontends and the C ABI link against.
#
#   Common       language profiles, cancellation, progress     CoreCommonLib
#   Audio        devices, recorder, player, resampler          AudioLib
#   Onnx         ONNX Runtime sessions (shared by Asr, Tts)    OnnxLib
#   Asr          speech -> phones (wav2vec2)                   AsrLib
#   Phonetics    text -> reference phones (espeak-ng)          PhoneticsLib
#   Scoring      phones -> score; pronunciation engines        ScoringLib
#   Prosody      pitch / energy, you vs reference              ProsodyLib
#   Tts          text -> speech (Kokoro, Supertonic)           TtsLib
#   Llm          phrase generation (llama.cpp)                 LlmLib
#   Translation  phrase translation (NLLB)                     TranslationLib
#   Models       model catalogue, downloads, hardware probe    ModelsLib
#   Downloader   HTTP download, conversion, local model store  DownloaderLib
#   Session      the practice loop                             SessionLib
#   Dictation    reading a text aloud, dictation mode          DictationLib
#   Stt          speech -> text (whisper.cpp)                  SttLib
#   Retelling    retelling a text, judged by content           RetellingLib
#   App          settings, shared devices and models, sessions  AppLib

# Test apps (WasapiSmokeTest, RecorderApp). On by default; -DLANGUAGETRAINER_BUILD_TESTS=OFF to skip.
option(LANGUAGETRAINER_BUILD_TESTS "Build Core tests" ON)

add_subdirectory(Common)
add_subdirectory(Audio)
add_subdirectory(Onnx)
add_subdirectory(Asr)
add_subdirectory(Phonetics)
add_subdirectory(Scoring)
add_subdirectory(Prosody)
add_subdirectory(Tts)
add_subdirectory(Llm)
add_subdirectory(Translation)
add_subdirectory(Models)
add_subdirectory(Downloader)
add_subdirectory(Session)
add_subdirectory(Dictation)
add_subdirectory(Stt)
add_subdirectory(Retelling)
add_subdirectory(App)

add_library(CoreLib INTERFACE)
target_link_libraries(CoreLib INTERFACE AppLib)


add_subdirectory(Tests)

