@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || goto :error
set "work=%TEMP%\Veilstone-test-%RANDOM%-%RANDOM%"
if not exist "veilstone.exe" goto :error
if not exist "Samples\sample.txt" goto :error
if not exist "Samples\mac-sample" goto :error
md "%work%" || goto :error
".\veilstone.exe" --version
if errorlevel 1 goto :error
echo [1/5] Read a sample encrypted on macOS
echo Veilstone-Test-Only-2026| ".\veilstone.exe" decrypt "Samples\mac-sample" -o "%work%\frommac" --password-stdin
if errorlevel 1 goto :error
".\veilstone.exe" compare "Samples\sample.txt" "%work%\frommac\sample.txt"
if errorlevel 1 goto :error
echo [2/5] Encrypt the sample on Windows
echo Veilstone-Test-Only-2026| ".\veilstone.exe" encrypt "Samples\sample.txt" -o "%work%\encrypted" --password-stdin
if errorlevel 1 goto :error
echo [3/5] Verify the new file and reject a wrong password
echo Veilstone-Test-Only-2026| ".\veilstone.exe" verify "%work%\encrypted" --password-stdin
if errorlevel 1 goto :error
echo Wrong-password-for-test| ".\veilstone.exe" verify "%work%\encrypted" --password-stdin >nul 2>nul
if not errorlevel 1 goto :error
echo [4/5] Decrypt and compare every byte
echo Veilstone-Test-Only-2026| ".\veilstone.exe" decrypt "%work%\encrypted" -o "%work%\roundtrip" --password-stdin
if errorlevel 1 goto :error
".\veilstone.exe" compare "Samples\sample.txt" "%work%\roundtrip\sample.txt"
if errorlevel 1 goto :error
echo [5/5] Reject empty passwords without creating an archive
echo.| ".\veilstone.exe" compress "Samples\sample.txt" -o "%work%\blocked" --password-stdin >nul 2>nul
if not errorlevel 1 goto :error
if exist "%work%\blocked" goto :error
echo.
echo PASS - Mac compatibility and Windows round trip verified.
echo Sample outputs: "%work%"
popd
if /I not "%~1"=="--batch" pause
exit /b 0

:error
echo.
echo FAIL - Check the message above. Extract the entire ZIP before running the test.
if /I not "%~1"=="--batch" pause
exit /b 1
