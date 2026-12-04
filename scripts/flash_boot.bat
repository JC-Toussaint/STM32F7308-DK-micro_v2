@echo off
rem ===========================================================================
rem  Programme le bootloader ExtMem_Boot dans la flash INTERNE (0x08000000).
rem  A faire UNE SEULE FOIS par carte (ou si le bootloader est modifie).
rem  Compiler d'abord le projet STM32F7308-DK-ExtMem_Boot (config Debug).
rem ===========================================================================
setlocal
if "%CUBEPROG%"=="" set CUBEPROG=C:\ST\STM32CubeIDE_2.1.1\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.win32_2.2.500.202603051304\tools\bin
set ELF=%~dp0..\ExtMem_Boot\Debug\STM32F7308-DK-ExtMem_Boot.elf

if not exist "%ELF%" (
  echo Fichier introuvable : %ELF%
  echo Compiler d'abord le projet STM32F7308-DK-ExtMem_Boot.
  exit /b 1
)
"%CUBEPROG%\STM32_Programmer_CLI.exe" -c port=SWD mode=UR -d "%ELF%" -v -rst
