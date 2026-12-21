@echo off
chcp 65001 >nul
cd /d "%~dp0xiaozhi-zhiban\panel"
set "PATH=%~dp0platform-tools;%PATH%"

echo 正在启动小智控制面板（浏览器将自动打开 http://localhost:3000）...
echo 提示：配置完成后直接关闭此窗口即可退出。
where python >nul 2>nul
if %errorlevel%==0 (
    python control_panel.py
) else (
    where py >nul 2>nul
    if %errorlevel%==0 (
        py -3 control_panel.py
    ) else (
        echo [错误] 未检测到 Python 3，请先安装 Python 3。
    )
)
echo.
pause
