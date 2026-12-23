@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || goto :error
set "work=%TEMP%\Veilstone-test-%RANDOM%-%RANDOM%"
if not exist "veilstone.exe" goto :error
if not exist "Samples\sample.txt" goto :error
if not exist "Samples\mac-sample" goto :error
md "%work%" || goto :error
echo Veilstone 0.1.0  /  Windows x64
echo [1/4] Read a sample encrypted on macOS
echo Veilstone-Test-Only-2026| ".\veilstone.exe" decrypt "Samples\mac-sample" -o "%work%\frommac" --password-stdin
if errorlevel 1 goto :error
".\veilstone.exe" compare "Samples\sample.txt" "%work%\frommac\sample.txt"
if errorlevel 1 goto :error
echo [2/4] Encrypt the sample on Windows
echo Veilstone-Test-Only-2026| ".\veilstone.exe" encrypt "Samples\sample.txt" -o "%work%\encrypted" --password-stdin
if errorlevel 1 goto :error
echo [3/4] Verify the new file and reject a wrong password
echo Veilstone-Test-Only-2026| ".\veilstone.exe" verify "%work%\encrypted" --password-stdin
if errorlevel 1 goto :error
echo Wrong-password-for-test| ".\veilstone.exe" verify "%work%\encrypted" --password-stdin >nul 2>nul
if not errorlevel 1 goto :error
echo [4/4] Decrypt and compare every byte
echo Veilstone-Test-Only-2026| ".\veilstone.exe" decrypt "%work%\encrypted" -o "%work%\roundtrip" --password-stdin
if errorlevel 1 goto :error
".\veilstone.exe" compare "Samples\sample.txt" "%work%\roundtrip\sample.txt"
if errorlevel 1 goto :error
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
