@echo off
chcp 65001 >nul
cd /d "%~dp0"
set "PATH=%~dp0platform-tools;%PATH%"

where python >nul 2>nul
if %errorlevel%==0 (
    python flash_tool.py
) else (
    where py >nul 2>nul
    if %errorlevel%==0 (
        py -3 flash_tool.py
    ) else (
        echo [错误] 未检测到 Python 3！
        echo 请先从 https://www.python.org/downloads/ 下载安装 Python 3（安装时务必勾选 Add Python to PATH）。
    )
)
echo.
pause
