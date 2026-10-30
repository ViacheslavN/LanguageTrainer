@echo off
rem Downloads facebook/wav2vec2-xlsr-53-espeak-cv-ft into ..\models\wav2vec2-source
rem (pinned commit, resumable, SHA-256 verified). Arguments go to the script, e.g.
rem   download_wav2vec2.bat -OutDir D:\models\wav2vec2-source
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0download_wav2vec2.ps1" %*
exit /b %errorlevel%
