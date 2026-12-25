#!/usr/bin/env bash
set -e

SHARE_DIR="$HOME/.local/share/isalab"
BIN_FILE="$HOME/.local/bin/isalab"
CONF_FILE="$HOME/.config/isalab/isalab.conf"
DESKTOP_FILE="$HOME/.local/share/applications/isalab.desktop"

rm -f "$BIN_FILE" "$DESKTOP_FILE"
rm -rf "$SHARE_DIR"

echo "DOSBox ISA Lab (isalab) desinstalado correctamente."
if [ -f "$CONF_FILE" ]; then
    echo "Tu configuracion personal se conservo en: $CONF_FILE"
    echo "(Borrala manualmente si ya no la necesitas.)"
fi
