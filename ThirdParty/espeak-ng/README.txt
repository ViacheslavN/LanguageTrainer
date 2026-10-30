espeak-ng 1.52.0 (GPL-3.0-or-later, see COPYING)
=================================================

espeak-ng-1.52.0-win-x64.zip  espeak-ng.dll + espeak-ng-data/ for Windows x64.
    The build of the espeakng-loader 0.2.4 wheel (PyPI), which the pronunciation
    scoring was calibrated with: another espeak-ng version may transcribe some
    words differently and shift scores.

Core/Phonetics loads the DLL at run time; CMake unpacks the archive into the build
folder and copies the DLL and the data next to the executables that use it
(languagetrainer_deploy_espeak in Core/Phonetics/CMakeLists.txt).

Source code of this version: https://github.com/espeak-ng/espeak-ng/releases/tag/1.52.0
(when distributing the DLL, the GPL requires offering this source).
