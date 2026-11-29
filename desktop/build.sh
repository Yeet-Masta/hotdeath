#!/bin/sh
# Builds the game for Linux, and for Windows too if MinGW is installed.
set -e
cd "$(dirname "$0")"
v -prod -o hotdeath .
echo "built ./hotdeath"
if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
	v -os windows -prod -o hotdeath.exe .
	echo "built ./hotdeath.exe"
fi
