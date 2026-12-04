@echo off
setlocal
set PATH=D:\Program Files\VSCodium\mingw64\bin;D:\Program Files\VSCodium;D:\Program Files\CMake\bin;%PATH%
cmake -S "%~dp0" -B "%~dp0build_win" -G Ninja ^
  -DCMAKE_MAKE_PROGRAM="D:\Program Files\VSCodium\Ninja.exe" ^
  -DCMAKE_CXX_COMPILER="D:\Program Files\VSCodium\mingw64\bin\g++.exe" ^
  -DCMAKE_BUILD_TYPE=Release || exit /b 1
ninja -C "%~dp0build_win" || exit /b 1
echo Built: %~dp0build_win\BeachLattice.exe
