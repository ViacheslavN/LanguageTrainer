@echo off
rem Downloads Kokoro-82M v1.0 ONNX (onnx-community/Kokoro-82M-v1.0-ONNX) into ..\models\kokoro:
rem the model and the 18 English voices, resumable, size and SHA-256 verified.
rem Arguments go to the script, e.g.  download_kokoro.bat -OutDir D:\models\kokoro
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0download_kokoro.ps1" %*
exit /b %errorlevel%
