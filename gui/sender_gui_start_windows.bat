@echo off
cd /d "%~dp0"
call :suche
if defined PY goto start

echo ESP32 Sender GUI - Python 3 wurde nicht gefunden.
echo Empfohlen: Python 3.12  -  Befehl:
echo    winget install -e --id Python.Python.3.12
where winget >nul 2>nul
if errorlevel 1 goto ohnewinget
set "A="
set /p A=Jetzt installieren? [j/N] 
if /i not "%A%"=="j" goto ende
winget install -e --id Python.Python.3.12
if errorlevel 1 goto fehler
call :suche
if defined PY goto start
echo Installiert. Bitte dieses Fenster schliessen und die Datei noch einmal starten.
goto ende

:ohnewinget
echo winget ist nicht vorhanden. Bitte Python hier laden und "Add to PATH" anhaken:
echo    https://www.python.org/downloads/
goto ende

:fehler
echo Installation nicht gelungen.
goto ende

:start
%PY% sender_gui.py
if errorlevel 1 pause
exit /b

:ende
pause
exit /b 1

:suche
set "PY="
py -3 -V >nul 2>nul && set "PY=py -3" && exit /b 0
python -V >nul 2>nul && set "PY=python" && exit /b 0
if exist "%LocalAppData%\Programs\Python\Python312\python.exe" set PY="%LocalAppData%\Programs\Python\Python312\python.exe"
exit /b 0
