@echo off
rem bao-nx: the Windows host toolchain on this PC (the base's names VS 18 Build Tools, MSYS2 clang 22 and Python 3.14,
rem which this machine does not have). Here:
rem   - MSVC 14.44 headers/libs + Windows SDK (VS 2022 Build Tools, vcvars64)
rem   - VS-bundled CMake and Ninja (never the MSYS2 cmake: it mangles Windows paths)
rem   - LLVM 20.1.8 clang driving the MSVC ABI (-target x86_64-pc-windows-msvc), linked with lld-link
rem   - Python 3.13 (the user's install)
rem Usage: call tools\pc_env.bat, then run cmake with %REX_CMAKE_COMPILERS%.
set "VSROOT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
set "PYDIR=%LOCALAPPDATA%\Programs\Python\Python313"
set "PATH=%PYDIR%;%PATH%"
set "LLVM_BIN=C:/Program Files/LLVM/bin"
set REX_CMAKE_COMPILERS="-DCMAKE_C_COMPILER=%LLVM_BIN%/clang.exe" "-DCMAKE_CXX_COMPILER=%LLVM_BIN%/clang++.exe" -DCMAKE_C_COMPILER_TARGET=x86_64-pc-windows-msvc -DCMAKE_CXX_COMPILER_TARGET=x86_64-pc-windows-msvc -DCMAKE_LINKER_TYPE=LLD "-DCMAKE_RC_COMPILER=%LLVM_BIN%/llvm-rc.exe" "-DCMAKE_AR=%LLVM_BIN%/llvm-ar.exe" "-DCMAKE_C_FLAGS=-march=x86-64-v2" "-DCMAKE_CXX_FLAGS=-march=x86-64-v2" "-DPYTHON_EXECUTABLE=%PYDIR%/python.exe" "-DPython3_EXECUTABLE=%PYDIR%/python.exe"
rem The code generator writes the loaded game image here (tools\post_codegen.py: ro_constants.py and the entry modes
rem of flush_mode_flow.py read it). Game data: never committed or distributed.
set "REXGLUE_DUMP_IMAGE=%~dp0..\out\renut_image.bin"
