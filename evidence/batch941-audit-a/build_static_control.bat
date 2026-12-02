@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /std:c++20 /utf-8 /MD /I include evidence\batch941-audit-a\static_channel_reconnect_probe_control.cpp /Fe:evidence\batch941-audit-a\static_channel_reconnect_probe_control.exe build\Release\rtsc_security.lib build\Release\rtsc_tls.lib build\Release\rtsc_tls_schannel.lib build\Release\rtsc_credssp.lib build\Release\rtsc_proto.lib build\Release\rtsc_crypto.lib build\Release\rtsc_util.lib secur32.lib crypt32.lib bcrypt.lib dbghelp.lib
if errorlevel 1 exit /b 1
exit /b 0
