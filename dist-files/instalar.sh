#!/usr/bin/env bash
set -e

SRC_DIR="$(cd "$(dirname "$0")" && pwd)"
SHARE_DIR="$HOME/.local/share/isalab"
BIN_DIR="$HOME/.local/bin"
CONF_DIR="$HOME/.config/isalab"
CONF_FILE="$CONF_DIR/isalab.conf"
DESKTOP_DIR="$HOME/.local/share/applications"
DESKTOP_FILE="$DESKTOP_DIR/isalab.desktop"

echo "========================================================"
echo "  Instalador de DOSBox ISA Lab (comando: isalab)"
echo "========================================================"

mkdir -p "$SHARE_DIR" "$BIN_DIR" "$CONF_DIR" "$DESKTOP_DIR"

rm -rf "$SHARE_DIR/lib" "$SHARE_DIR/proteus" "$SHARE_DIR/tools"
cp "$SRC_DIR/dosbox" "$SHARE_DIR/dosbox"
chmod +x "$SHARE_DIR/dosbox"
cp "$SRC_DIR/dosbox-isa-lab.conf" "$SHARE_DIR/dosbox-isa-lab.conf"

if [ -d "$SRC_DIR/lib" ]; then
    cp -a "$SRC_DIR/lib" "$SHARE_DIR/lib"
fi
if [ -d "$SRC_DIR/proteus" ]; then
    cp -a "$SRC_DIR/proteus" "$SHARE_DIR/proteus"
fi
if [ -d "$SRC_DIR/tools" ]; then
    cp -a "$SRC_DIR/tools" "$SHARE_DIR/tools"
fi
if [ -f "$SRC_DIR/LEEME_ESTUDIANTES.txt" ]; then
    cp "$SRC_DIR/LEEME_ESTUDIANTES.txt" "$SHARE_DIR/LEEME_ESTUDIANTES.txt"
fi

if [ ! -f "$CONF_FILE" ]; then
    cp "$SHARE_DIR/dosbox-isa-lab.conf" "$CONF_FILE"
    echo "[OK] Configuracion inicial creada en: $CONF_FILE"
else
    echo "[OK] Configuracion existente conservada: $CONF_FILE"
fi

cat > "$BIN_DIR/isalab" << 'EOF'
#!/usr/bin/env bash
set -e
SHARE="$HOME/.local/share/isalab"
CONF="$HOME/.config/isalab/isalab.conf"
if [ ! -f "$CONF" ]; then
    mkdir -p "$(dirname "$CONF")"
    cp "$SHARE/dosbox-isa-lab.conf" "$CONF"
fi
export LD_LIBRARY_PATH="$SHARE/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
for arg in "$@"; do
    if [ "$arg" = "-conf" ]; then
        exec "$SHARE/dosbox" "$@"
    fi
done
exec "$SHARE/dosbox" -conf "$CONF" "$@"
EOF
chmod +x "$BIN_DIR/isalab"

cat > "$DESKTOP_FILE" << 'EOF'
[Desktop Entry]
Name=DOSBox ISA Lab
Comment=Emulador x86 con bus ISA virtual (Intel 8255A sobre TCP)
Exec=isalab
Terminal=false
Type=Application
Categories=Development;Electronics;Emulator;
EOF

echo "[OK] Comando instalado en: $BIN_DIR/isalab"
echo "[OK] Acceso de menu creado en: $DESKTOP_FILE"
echo "[OK] Archivos de programa en: $SHARE_DIR"

case ":$PATH:" in
    *":$BIN_DIR:"*)
        echo ""
        echo "Instalacion completa! Ya puedes ejecutar: isalab"
        ;;
    *)
        echo ""
        echo "[AVISO] $BIN_DIR no esta en tu PATH."
        echo "Agrega esta linea a tu ~/.bashrc (o ~/.zshrc) y abre una nueva terminal:"
        echo "  export PATH=\"\$HOME/.local/bin:\$PATH\""
        ;;
esac
