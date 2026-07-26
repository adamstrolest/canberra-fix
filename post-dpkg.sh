#!/bin/sh
# Re-apply canberra shim fix after any dpkg operation involving libcanberra.
# This ensures the fix survives apt upgrade.
if dpkg -l 2>/dev/null | grep -q '^[ii].*libcanberra'; then
    /home/adam/canberra-fix/deploy.sh 2>/dev/null || true
fi
