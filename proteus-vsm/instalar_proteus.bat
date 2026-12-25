@echo off
setlocal enabledelayedexpansion

set "SILENT=0"
if /I "%~1"=="/silent" set "SILENT=1"

if "%SILENT%"=="0" (
    echo ============================================================
    echo   Instalador de componentes DOSBox ISA Lab para Proteus 8
    echo ============================================================
    echo.
)

set "SRC_DIR=%~dp0"
set "FOUND=0"
set "FAILED=0"

for %%D in (
    "C:\Program Files (x86)\Labcenter Electronics\Proteus 8 Professional\DATA"
    "C:\Program Files\Labcenter Electronics\Proteus 8 Professional\DATA"
    "C:\ProgramData\Labcenter Electronics\Proteus 8 Professional"
) do (
    if exist "%%~D\MODELS" (
        if exist "%%~D\LIBRARY" (
            if "%SILENT%"=="0" echo [OK] Proteus encontrado en: %%~D
            copy /Y "%SRC_DIR%EXTBUS8255.DLL" "%%~D\MODELS\EXTBUS8255.DLL" >nul
            if errorlevel 1 (
                if "%SILENT%"=="0" echo [ERROR] No se pudo copiar EXTBUS8255.DLL. Ejecuta como Administrador.
                set "FAILED=1"
            ) else (
                if "%SILENT%"=="0" echo       -^> EXTBUS8255.DLL instalada en MODELS\
            )
            copy /Y "%SRC_DIR%DOSBOX_ISA_LAB.LIB" "%%~D\LIBRARY\DOSBOX_ISA_LAB.LIB" >nul
            if errorlevel 1 (
                if "%SILENT%"=="0" echo [ERROR] No se pudo copiar DOSBOX_ISA_LAB.LIB. Ejecuta como Administrador.
                set "FAILED=1"
            ) else (
                if "%SILENT%"=="0" echo       -^> DOSBOX_ISA_LAB.LIB instalada en LIBRARY\
            )
            set "FOUND=1"
        )
    )
)

if "%FOUND%"=="0" (
    if "%SILENT%"=="1" (
        exit /b 0
    )
    echo [AVISO] No se encontro Proteus 8 en las rutas estandar.
    echo Pega la ruta completa de tu carpeta DATA de Proteus
    echo (ejemplo: D:\Proteus 8 Professional\DATA)
    set /p CUSTOM_DATA="Ruta DATA: "
    if exist "!CUSTOM_DATA!\MODELS" (
        copy /Y "%SRC_DIR%EXTBUS8255.DLL" "!CUSTOM_DATA!\MODELS\EXTBUS8255.DLL" >nul
        if errorlevel 1 set "FAILED=1"
        copy /Y "%SRC_DIR%DOSBOX_ISA_LAB.LIB" "!CUSTOM_DATA!\LIBRARY\DOSBOX_ISA_LAB.LIB" >nul
        if errorlevel 1 set "FAILED=1"
        set "FOUND=1"
    ) else (
        echo [ERROR] No se encontraron MODELS\ y LIBRARY\ dentro de "!CUSTOM_DATA!".
        set "FAILED=1"
    )
)

if "%SILENT%"=="1" exit /b %FAILED%

echo.
if "%FAILED%"=="1" (
    echo Instalacion incompleta. Haz clic derecho sobre este archivo y elige:
    echo "Ejecutar como administrador".
) else (
    echo Instalacion completada con exito!
    echo Abre Proteus y busca el componente: DOSBOX_8255_DB25
)
echo.
pause
