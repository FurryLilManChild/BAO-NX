@echo off
rem bao-nx: builds a target of the host SDK configured by tools\cfg_host.bat (out\host).
call "%~dp0pc_env.bat" || exit /b 1
cmake --build "%~dp0..\out\host" --target %1 -j 8
