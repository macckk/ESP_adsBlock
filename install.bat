@echo off
chcp 65001 >nul
cd /d "%~dp0"
where py >nul 2>nul && (py -3 install.py %* & goto :end)
where python >nul 2>nul && (python install.py %* & goto :end)
echo Python 3 nao encontrado. Instale em https://www.python.org/downloads/ (marque "Add python.exe to PATH") e rode de novo.
:end
pause
