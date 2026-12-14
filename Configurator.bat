@echo off
rem Открывает окно, где выбирают плату и модули и собирают прошивку. Нужен Python 3 с сайта python.org
chcp 65001 >nul
cd /d "%~dp0"
py -3 -c "import tkinter" >nul 2>nul && start "" pyw -3 Configurator.py && exit /b
python -c "import tkinter" >nul 2>nul && start "" pythonw Configurator.py && exit /b
for /d %%D in ("%LOCALAPPDATA%\Programs\Python\Python3*" "%ProgramFiles%\Python3*") do if exist "%%D\pythonw.exe" if exist "%%D\Lib\tkinter" (start "" "%%D\pythonw.exe" Configurator.py & exit /b)
echo Не найден Python 3. Установите его с сайта python.org и запустите этот файл ещё раз.
pause
