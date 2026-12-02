@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /std:c++20 /utf-8 /MD /I include evidence\batch941-audit-a\drdynvc_reliable_failure_probe.cpp /Fe:evidence\batch941-audit-a\drdynvc_reliable_failure_probe.exe build\Release\rtsc_drdynvc.lib build\Release\rtsc_proto.lib build\Release\rtsc_crypto.lib build\Release\rtsc_util.lib bcrypt.lib dbghelp.lib
cl /nologo /EHsc /std:c++20 /utf-8 /MD /I include evidence\batch941-audit-a\drdynvc_reliable_success_control.cpp /Fe:evidence\batch941-audit-a\drdynvc_reliable_success_control.exe build\Release\rtsc_drdynvc.lib build\Release\rtsc_proto.lib build\Release\rtsc_crypto.lib build\Release\rtsc_util.lib bcrypt.lib dbghelp.lib
exit /b %ERRORLEVEL%
