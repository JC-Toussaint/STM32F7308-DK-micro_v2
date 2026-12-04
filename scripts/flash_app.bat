@echo off
rem ===========================================================================
rem  Programme l'application dans la flash QSPI externe (0x90000000) avec le
rem  loader externe de la carte, puis redemarre la carte.
rem  A refaire apres chaque compilation (le code s'execute depuis la QSPI).
rem  Le bootloader (flash_boot.bat) doit avoir ete programme au moins une fois.
rem ===========================================================================
setlocal
if "%CUBEPROG%"=="" set CUBEPROG=C:\ST\STM32CubeIDE_2.1.1\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.win32_2.2.500.202603051304\tools\bin
set LOADER=%CUBEPROG%\ExternalLoader\MX25L512G_STM32F7308-DISCO.stldr
set ELF=%~dp0..\Debug\STM32F7308-DK-micro_v2.elf

if not exist "%ELF%" (
  echo Fichier introuvable : %ELF%
  echo Compiler d'abord le projet STM32F7308-DK-micro_v2.
  exit /b 1
)
"%CUBEPROG%\STM32_Programmer_CLI.exe" -c port=SWD mode=UR -el "%LOADER%" -d "%ELF%" -v -rst
