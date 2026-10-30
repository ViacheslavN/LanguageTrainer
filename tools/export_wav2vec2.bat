@echo off
rem ---------------------------------------------------------------------------
rem  Export the wav2vec2 phoneme model to ONNX for LanguageTrainer (one time).
rem
rem    export_wav2vec2.bat                 export model.onnx + vocab.json + model.json
rem    export_wav2vec2.bat golden          golden data from the phrases the test app saved
rem                                        (<out>\recordings\*.wav), for AsrParityTest
rem    export_wav2vec2.bat publish <user>/<repo>
rem                                        upload the export to Hugging Face and write the
rem                                        repository into Core\Downloader\ModelCatalog.cpp
rem
rem  The first run creates a Python environment of its own (tools\.venv-export, about
rem  1 GB: CPU-only torch, transformers, onnx, onnxruntime). Nothing else is needed:
rem  no phonemizer, no espeak-ng.
rem
rem    PYTHON     Python 3.10-3.12 to create it with  (default C:\Python312\python.exe)
rem    MODEL_SRC  original model: a folder or a Hub id (default ..\models\wav2vec2-source
rem               when it exists, else facebook/wav2vec2-xlsr-53-espeak-cv-ft, downloaded)
rem    MODEL_OUT  output folder                      (default ..\models\wav2vec2-phoneme)
rem ---------------------------------------------------------------------------
setlocal EnableExtensions
set "ROOT=%~dp0.."
set "VENV=%~dp0.venv-export"
set "VPY=%VENV%\Scripts\python.exe"
if not defined PYTHON set "PYTHON=C:\Python312\python.exe"
if not defined MODEL_OUT set "MODEL_OUT=%ROOT%\models\wav2vec2-phoneme"
if not defined MODEL_SRC (
    if exist "%ROOT%\models\wav2vec2-source\config.json" (
        set "MODEL_SRC=%ROOT%\models\wav2vec2-source"
    ) else (
        set "MODEL_SRC=facebook/wav2vec2-xlsr-53-espeak-cv-ft"
    )
)
set "PYTHONIOENCODING=utf-8"

rem --- 1. the export environment (once) -------------------------------------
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
    echo [setup] installing transformers, onnx, onnxruntime, soundfile, librosa
    "%VPY%" -m pip install transformers onnx onnxscript onnxruntime soundfile librosa || exit /b 1
)

rem --- 2. what to do -----------------------------------------------------------
if /i "%~1"=="golden" (
    "%VPY%" "%~dp0export_wav2vec2.py" --model "%MODEL_SRC%" --out "%MODEL_OUT%" --golden-only --wav "%MODEL_OUT%\recordings"
    exit /b %errorlevel%
)
if /i "%~1"=="publish" (
    if "%~2"=="" (
        echo usage: export_wav2vec2.bat publish ^<user^>/^<repo^>
        echo        log in first: "%VENV%\Scripts\hf.exe" auth login
        exit /b 2
    )
    "%VPY%" "%~dp0publish_model.py" --dir "%MODEL_OUT%" --repo "%~2" --upload --write-catalog
    exit /b %errorlevel%
)

echo [export] %MODEL_SRC% -^> %MODEL_OUT%
"%VPY%" "%~dp0export_wav2vec2.py" --model "%MODEL_SRC%" --out "%MODEL_OUT%" --name facebook/wav2vec2-xlsr-53-espeak-cv-ft %*
exit /b %errorlevel%
