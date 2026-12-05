@echo off
rem Окружение для сборки ZAVIRIA на Qt: компилятор VS 18, CMake и Ninja из VS, Qt 6.12.1.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;C:\Qt\6.12.1\msvc2022_64\bin;%PATH%"
set "CMAKE_PREFIX_PATH=C:\Qt\6.12.1\msvc2022_64"
set VSLANG=1033
%*
