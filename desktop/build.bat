@echo off
rem Builds the game and runs the engine tests (Windows, Visual Studio 2022).
rem Output: build\Release\hotdeath.exe
cd /d "%~dp0"
cmake -S . -B build || exit /b 1
cmake --build build --config Release --parallel || exit /b 1
ctest --test-dir build -C Release --output-on-failure || exit /b 1
echo Built build\Release\hotdeath.exe
