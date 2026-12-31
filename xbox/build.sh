#!/bin/bash
# Compila o default.xex do Red Ball 4 com a toolchain aberta.
# Saida: ../build/redball4/default.xex (+ app.elf com simbolos)
set -e
cd "$(dirname "$0")"
. ../toolchain/env.sh
make "$@"
OUT=../build/redball4/default.xex
echo "--- $OUT"
ls -l "$OUT"
printf 'magic: '
head -c 4 "$OUT"
echo
sha256sum "$OUT"
