@echo off
rem Предпросмотр нового интерфейса (папка web) на имитаторе платы. Настоящая плата не нужна. Нужен Python 3 с сайта python.org
chcp 65001 >nul
cd /d "%~dp0web\preview"
py -3 -c "import tkinter" >nul 2>nul && start "" pyw -3 preview.pyw && exit /b
python -c "import tkinter" >nul 2>nul && start "" pythonw preview.pyw && exit /b
for /d %%D in ("%LOCALAPPDATA%\Programs\Python\Python3*" "%ProgramFiles%\Python3*") do if exist "%%D\pythonw.exe" if exist "%%D\Lib\tkinter" (start "" "%%D\pythonw.exe" preview.pyw & exit /b)
echo Не найден Python 3. Установите его с сайта python.org и запустите этот файл ещё раз.
pause
