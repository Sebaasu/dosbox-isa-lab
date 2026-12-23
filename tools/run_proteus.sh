#!/usr/bin/env bash
set -e
export WINEPREFIX="$HOME/.wine-proteus"
exec wine "C:\\Program Files\\Labcenter Electronics\\Proteus 8 Professional\\BIN\\PDS.EXE" "$@"
