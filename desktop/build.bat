@echo off
rem Builds hotdeath.exe on Windows (needs V and a C compiler: gcc/MinGW or MSVC).
cd /d "%~dp0"
v -prod -o hotdeath.exe .
