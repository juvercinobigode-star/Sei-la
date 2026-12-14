@echo off
docker run --rm -v "%cd%":/src -w /src pspdev/pspdev:latest make clean all
if errorlevel 1 exit /b 1
mkdir dist\PSP\GAME\MiniCraft 2>nul
copy /Y EBOOT.PBP dist\PSP\GAME\MiniCraft\
echo Pronto: copie a pasta dist\PSP para o cartao de memoria do PSP.
