@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
"C:\Program Files\CMake\bin\cmake.exe" --build "C:\Users\od1n\Desktop\screenmirror\screenmirror-cpp\build" --config Release --parallel
