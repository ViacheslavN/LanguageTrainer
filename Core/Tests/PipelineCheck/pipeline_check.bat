@echo off
rem ---------------------------------------------------------------------------
rem  Compare the C++ pipeline (PipelineCheck.exe) with the reference Python pipeline
rem  on recorded phrases: recognized phones, score, grade and word levels.
rem
rem    pipeline_check.bat <reference root> [wav files or folders]
rem
rem  <reference root>  folder of the reference Python application (holds 'pronunciation')
rem  default input     ..\..\..\models\wav2vec2-phoneme\recordings\*.wav; the phrase of
rem                    x.wav is read from x.txt beside it (the test app writes it)
rem
rem  Build PipelineCheck first (any configuration). The first run creates a Python
rem  environment of its own (tools\.venv-check, about 1 GB: CPU-only torch, transformers,
rem  onnxruntime, phonemizer-fork, espeakng-loader 0.2.4 = espeak-ng 1.52.0, panphon 0.22.2, librosa).
rem
rem    PYTHON     Python 3.10-3.12 to create it with  (default C:\Python312\python.exe)
rem    MODEL_SRC  the original PyTorch model folder  (default models\wav2vec2-source)
rem    MODEL_OUT  the ONNX export folder             (default models\wav2vec2-phoneme)
rem    CHECK_EXE  PipelineCheck.exe                  (default: newest under cmake-build-*)
rem ---------------------------------------------------------------------------
setlocal EnableExtensions
rem the script folder, taken before "shift" (which moves %0 too)
set "HERE=%~dp0"
set "ROOT=%HERE%..\..\.."
set "VENV=%ROOT%\tools\.venv-check"
set "VPY=%VENV%\Scripts\python.exe"
if not defined PYTHON set "PYTHON=C:\Python312\python.exe"
if not defined MODEL_SRC set "MODEL_SRC=%ROOT%\models\wav2vec2-source"
if not defined MODEL_OUT set "MODEL_OUT=%ROOT%\models\wav2vec2-phoneme"
set "PYTHONIOENCODING=utf-8"
set "PYTHONUTF8=1"
chcp 65001 >nul

if "%~1"=="" (
    echo usage: pipeline_check.bat ^<reference root^> [wav files or folders]
    exit /b 2
)

if not exist "%VPY%" (
    if not exist "%PYTHON%" (
        echo [error] Python not found: %PYTHON%
        echo         Set PYTHON to a Python 3.10-3.12 python.exe and try again.
        exit /b 1
    )
    echo [setup] creating %VENV%
    "%PYTHON%" -m venv "%VENV%" || exit /b 1
    "%VPY%" -m pip install --upgrade pip || exit /b 1
    echo [setup] installing CPU-only torch
    "%VPY%" -m pip install torch --index-url https://download.pytorch.org/whl/cpu || exit /b 1
    echo [setup] installing transformers, onnxruntime, soundfile, phonemizer-fork, espeakng-loader, panphon
    "%VPY%" -m pip install "transformers>=5.3" "numpy<2.5" onnxruntime soundfile "phonemizer-fork==3.3.2" "espeakng-loader==0.2.4" "panphon==0.22.2" librosa || exit /b 1
)
rem librosa (the reference resamples the TTS take with it) came later: add it to an older environment
"%VPY%" -c "import librosa" >nul 2>&1 || "%VPY%" -m pip install librosa "numpy<2.5" || exit /b 1

set "REFERENCE=%~1"
shift
set "INPUTS="
:collect
if "%~1"=="" goto run
set INPUTS=%INPUTS% "%~1"
shift
goto collect

:run
set "CPPARG="
if defined CHECK_EXE set CPPARG=--cpp "%CHECK_EXE%"
"%VPY%" "%HERE%pipeline_check.py" --reference "%REFERENCE%" --source-model "%MODEL_SRC%" --onnx-model "%MODEL_OUT%" %CPPARG% %INPUTS%
exit /b %errorlevel%
