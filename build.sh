#!/bin/sh
# Linux/MSYS2 with 32-bit MinGW
i686-w64-mingw32-g++ -std=c++17 -Wall -O2 -fno-exceptions -fno-rtti -mstackrealign -shared -static -s -o GWFireworks.dll dll.cpp
i686-w64-mingw32-g++ -std=c++17 -Wall -O2 -fno-exceptions -fno-rtti -municode -mwindows -static -s -o GWFireworks.exe start.cpp
# Or with Zig (pip install ziglang), which built the release files:
# python -m ziglang cc -target x86-windows-gnu -std=c++17 -Wall -O2 -fno-exceptions -fno-rtti -mstackrealign -shared -s -o GWFireworks.dll dll.cpp
# python -m ziglang cc -target x86-windows-gnu -std=c++17 -Wall -O2 -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows -s -o GWFireworks.exe start.cpp
