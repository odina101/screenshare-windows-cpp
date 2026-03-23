@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
"C:\Program Files\CMake\bin\cmake.exe" -B "C:\Users\od1n\Desktop\screenmirror\screenmirror-cpp\build" -S "C:\Users\od1n\Desktop\screenmirror\screenmirror-cpp" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.7.3/msvc2019_64 -DFFMPEG_DIR=C:/ffmpeg
