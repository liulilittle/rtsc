@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
rem %1 = d2d cpp, %2 = output suffix
cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /I include /I src\ui evidence\batch942-audit-a\d2d_fallback_probe.cpp src\ui\window.cpp src\ui\window_win32.cpp %~1 src\ui\surface.cpp src\ui\connection_bar.cpp src\clipboard\clipboard.cpp src\clipboard\drop_files.cpp /Fe:evidence\batch942-audit-a\d2d_fallback_probe_%~2.exe user32.lib gdi32.lib d2d1.lib dwmapi.lib shell32.lib ole32.lib advapi32.lib
exit /b %ERRORLEVEL%
