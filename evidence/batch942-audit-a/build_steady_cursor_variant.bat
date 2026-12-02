@echo off
rem arg1 = graphics.cpp variant, arg2 = output suffix
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
if not exist evidence\batch942-audit-a\obj_%~2 mkdir evidence\batch942-audit-a\obj_%~2
cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /I include /I src\client /c %~1 /Fo:evidence\batch942-audit-a\obj_%~2\graphics_variant.obj
if errorlevel 1 exit /b 1
cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /I include /I src\ui /I src\client evidence\batch942-audit-a\steady_cursor_probe.cpp src\ui\window.cpp src\ui\window_win32.cpp src\ui\window_win32_d2d.cpp src\ui\surface.cpp src\ui\connection_bar.cpp src\clipboard\clipboard.cpp src\clipboard\drop_files.cpp evidence\batch942-audit-a\obj_%~2\graphics_variant.obj /Fe:evidence\batch942-audit-a\steady_cursor_probe_%~2.exe /link /LIBPATH:build\ui-main rtsc_client.lib rtsc_proto.lib rtsc_ui.lib rtsc_util.lib rtsc_render.lib rtsc_cliprdr.lib rtsc_security.lib rtsc_tls.lib rtsc_tls_schannel.lib rtsc_credssp.lib rtsc_net.lib rtsc_rail.lib rtsc_urbrdc.lib rtsc_wav_recorder.lib rtsc_crypto.lib user32.lib gdi32.lib d2d1.lib dwmapi.lib secur32.lib crypt32.lib ws2_32.lib bcrypt.lib ntdll.lib dbghelp.lib winmm.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib
exit /b %ERRORLEVEL%
