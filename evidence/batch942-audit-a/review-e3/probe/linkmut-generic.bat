@echo off
setlocal
set BAT=C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat
call "%BAT%" >nul 2>&1
if errorlevel 1 (echo VCVARS_FAIL & exit /b 9)

set D=%~1
set MEMBER=%~2
set MUTOBJ=%~3
set TESTOBJ=%~4
set OUTEXE=%~5
set B=F:\rtsc\build\ui-main

if not exist "%TESTOBJ%" (echo TESTOBJ_MISSING:%TESTOBJ% & exit /b 4)

if exist "%D%\rtsc_client_mut.lib" del /q "%D%\rtsc_client_mut.lib"
copy /y "%B%\rtsc_client.lib" "%D%\rtsc_client_mut.lib" >nul
lib /nologo "%D%\rtsc_client_mut.lib" /remove:%MEMBER% >nul 2>&1
if errorlevel 1 (echo LIB_REMOVE_FAIL & exit /b 7)
lib /nologo "%D%\rtsc_client_mut.lib" "%MUTOBJ%" >nul 2>&1
if errorlevel 1 (echo LIB_ADD_FAIL & exit /b 6)

link /nologo /OUT:"%OUTEXE%" /machine:x64 /INCREMENTAL:NO /subsystem:console ^
 "%TESTOBJ%" ^
 "%D%\rtsc_client_mut.lib" ^
 "%B%\rtsc_proto.lib" "%B%\rtsc_ui.lib" "%B%\rtsc_util.lib" "%B%\rtsc_render.lib" ^
 "%B%\rtsc_cliprdr.lib" "%B%\rtsc_security.lib" "%B%\rtsc_tls.lib" "%B%\rtsc_tls_schannel.lib" ^
 "%B%\rtsc_credssp.lib" "%B%\rtsc_net.lib" "%B%\rtsc_rail.lib" "%B%\rtsc_urbrdc.lib" ^
 "%B%\rtsc_wav_recorder.lib" "%B%\rtsc_crypto.lib" ^
 gdi32.lib d2d1.lib dwmapi.lib user32.lib secur32.lib crypt32.lib ws2_32.lib ^
 bcrypt.lib ntdll.lib dbghelp.lib winmm.lib kernel32.lib winspool.lib shell32.lib ^
 ole32.lib oleaut32.lib uuid.lib comdlg32.lib advapi32.lib > "%D%\link.log" 2>&1
if errorlevel 1 (echo LINK_FAIL & type "%D%\link.log" & exit /b 5)
echo LINK_OK
exit /b 0
