@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /O2 /EHsc /std:c++17 /utf-8 main.cpp /Fe:sakura-proto.exe dxgi.lib >build.log 2>&1
echo exit %errorlevel%
