@echo off
setlocal
pushd "%~dp0"
if defined XC_PYTHON goto run
set "XC_PYTHON=%USERPROFILE%\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe"
if exist "%XC_PYTHON%" goto run
set "XC_PYTHON=python"
:run
"%XC_PYTHON%" tools\build\build.py %*
set "XC_BUILD_RESULT=%ERRORLEVEL%"
if not "%XC_BUILD_RESULT%"=="0" echo BUILD FAILED. Exit code: %XC_BUILD_RESULT%
popd
exit /b %XC_BUILD_RESULT%
