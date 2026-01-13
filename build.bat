@echo off
chcp 65001 > nul
title Socks5 to HTTPS 代理 - 进阶优化编译脚本（x64）

:: 定义颜色常量
set "RED=[91m"
set "GREEN=[92m"
set "YELLOW=[93m"
set "RESET=[0m"

:: ======================================
:: 步骤1：初始化 VS2022 x64 编译环境
:: ======================================
echo [%GREEN%1/5%RESET%] 正在初始化 Visual Studio 2022 x64 编译环境...
call "C:\software\MicrosoftVisual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64

if %errorlevel% neq 0 (
    echo [%RED%错误%RESET%] VS2022 x64 环境初始化失败！
    echo [%YELLOW%提示%RESET%] 请检查 VS2022 安装路径是否正确，或是否已安装 "桌面开发使用C++" 组件
    pause
    exit /b 1
)
echo [%GREEN%成功%RESET%] 编译环境初始化完成！

:: ======================================
:: 步骤2：切换到脚本所在目录
:: ======================================
echo.
echo [%GREEN%2/5%RESET%] 切换到脚本所在工作目录...
cd /d %~dp0
if %errorlevel% neq 0 (
    echo [%RED%错误%RESET%] 切换工作目录失败！
    pause
    exit /b 1
)
echo [%GREEN%成功%RESET%] 当前工作目录：%cd%

:: ======================================
:: 步骤3：检查源码文件是否存在
:: ======================================
echo.
echo [%GREEN%3/5%RESET%] 检查源码文件完整性...
set "SOURCE_FILES=main.c socks5_client.c https_proxy.c"
set "HEADER_FILES=socket_util.h socks5_client.h https_proxy.h"
set "MISS_FILE=0"

for %%f in (%SOURCE_FILES% %HEADER_FILES%) do (
    if not exist "%%f" (
        echo [%YELLOW%警告%RESET%] 缺失文件：%%f
        set "MISS_FILE=1"
    )
)

if %MISS_FILE% equ 1 (
    echo [%RED%错误%RESET%] 源码文件不完整，无法继续编译！
    pause
    exit /b 1
)
echo [%GREEN%成功%RESET%] 所有源码文件均存在！

:: ======================================
:: 步骤4：执行进阶优化编译命令
:: ======================================
echo.
echo [%GREEN%4/5%RESET%] 正在执行进阶优化编译...
cl /nologo /Os /utf-8 /MT /GL /Gy /Fe:https2socks5.exe %SOURCE_FILES% /link ws2_32.lib /LTCG /OPT:REF /OPT:ICF /NOLOGO /DEBUG:NONE /PDB:NONE

if %errorlevel% equ 0 (
    echo [%GREEN%成功%RESET%] 程序编译完成（进阶优化版）！
) else (
    echo [%RED%错误%RESET%] 程序编译失败！
    pause
    exit /b 1
)

:: ======================================
:: 步骤5：清理临时文件
:: ======================================
echo.
echo [%GREEN%5/5%RESET%] 清理编译临时文件...
del /f /q *.obj > nul 2>&1
del /f /q *.pdb > nul 2>&1
echo [%GREEN%成功%RESET%] 所有临时文件清理完成！

:: ======================================
:: 编译完成汇总提示
:: ======================================
echo.
echo ==============================================
echo [%GREEN%编译汇总%RESET%]
echo 可执行文件：%cd%\socks5-to-https.exe
echo 优化级别：体积优先（/Os）+ 全程序优化（/GL/LTCG）
echo 运行依赖：无外部 VC 运行时（静态链接 /MT）
echo 下一步操作：
echo  1. 启动远端 Socks5 服务器（默认 127.0.0.1:1080）
echo  2. 双击运行 socks5-to-https.exe，监听 8888 端口
echo  3. 客户端配置 HTTPS 代理为 127.0.0.1:8888
echo ==============================================
pause
exit /b 0
