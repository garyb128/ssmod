@echo off
rem Builds build\dinput8.dll (x86). Usage: build.bat [deploy]
rem Needs Visual Studio 2022 Build Tools (C++ x86), CMake and Ninja. Adjust the vcvars32 path for other editions.
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build\build.ninja cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build build || exit /b 1
if "%1"=="deploy" copy /y build\dinput8.dll .. >nul && if not exist ..\ssmod.ini copy ssmod.ini .. >nul
