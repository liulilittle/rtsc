@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /I include /I src\client evidence\batch942-audit-a\fit_budget_probe.cpp /Fe:evidence\batch942-audit-a\fit_budget_probe.exe /link /LIBPATH:build\ui-main rtsc_client.lib rtsc_proto.lib rtsc_ui.lib rtsc_util.lib rtsc_render.lib rtsc_cliprdr.lib rtsc_security.lib rtsc_tls.lib rtsc_tls_schannel.lib rtsc_credssp.lib rtsc_net.lib rtsc_rail.lib rtsc_urbrdc.lib rtsc_wav_recorder.lib rtsc_crypto.lib user32.lib gdi32.lib d2d1.lib dwmapi.lib secur32.lib crypt32.lib ws2_32.lib bcrypt.lib ntdll.lib dbghelp.lib winmm.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib
exit /b %ERRORLEVEL%
