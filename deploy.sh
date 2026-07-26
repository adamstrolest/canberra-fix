#!/bin/bash
# canberra-fix: replaces broken libcanberra-pulse.so with a shim that
# plays sounds via pw-play (native PipeWire) instead of PulseAudio.
# Run as root (pkexec ./deploy.sh or sudo ./deploy.sh)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SHIM_SRC="$SCRIPT_DIR/canberra-ltx-shim.c"
SHIM_BIN="$SCRIPT_DIR/libcanberra-ltx-shim.so"
CANBERRA_DIR="/usr/lib/x86_64-linux-gnu/libcanberra-0.30"
SHIM_DEST="$CANBERRA_DIR/libcanberra-ltx-shim.so"

echo "=== canberra-fix deploy ==="

# Compile if source is newer than binary
if [ "$SHIM_SRC" -nt "$SHIM_BIN" ] 2>/dev/null; then
    echo "Compiling shim..."
    gcc -shared -fPIC -o "$SHIM_BIN" "$SHIM_SRC" -lpthread -ldl
fi

# Install shim
echo "Installing shim..."
cp "$SHIM_BIN" "$SHIM_DEST"
chmod 755 "$SHIM_DEST"

# Add NEEDED to pulse.so if not already present
for drv in libcanberra-pulse.so libcanberra-alsa.so; do
    DRV_PATH="$CANBERRA_DIR/$drv"
    if [ -f "$DRV_PATH" ]; then
        if ! readelf -d "$DRV_PATH" 2>/dev/null | grep -q libcanberra-ltx-shim; then
            echo "Patching $drv..."
            patchelf --add-needed libcanberra-ltx-shim.so "$DRV_PATH"
        else
            echo "$drv already patched."
        fi
    fi
done

echo "=== Done ==="
echo "If sounds still don't work, restart plasmashell or log out/in."
