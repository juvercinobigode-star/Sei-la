#!/bin/sh
# Compila usando Docker (nao precisa instalar o SDK do PSP)
set -e
docker run --rm -v "$(pwd)":/src -w /src pspdev/pspdev:latest make clean all
mkdir -p dist/PSP/GAME/MiniCraft
cp EBOOT.PBP dist/PSP/GAME/MiniCraft/
echo "Pronto: copie a pasta dist/PSP para o cartao de memoria do PSP."
