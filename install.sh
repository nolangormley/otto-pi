#!/bin/sh
# Run on the Mac from this folder: installs the louder-Nuke build on the Pi 2B and restarts OTTO.
# Same tree as the drums build (DRUMS + software volume), plus the Nuke level fix (otto-pi PR 18).
set -e
PI="beep@beepboop.local"
KEY="$HOME/.ssh/id_rsa_yas"
scp -i "$KEY" otto "$PI":/tmp/otto
ssh -i "$KEY" "$PI" 'set -e
  D=/opt/beepboop/otto
  sudo systemctl stop beepboop-otto 2>/dev/null || true
  sudo cp $D/otto $D/otto.before-nuke-level
  sudo install -m 755 /tmp/otto $D/otto
  sudo systemctl start beepboop-otto 2>/dev/null || true
  echo "Installed. Undo: sudo cp $D/otto.before-nuke-level $D/otto && sudo systemctl restart beepboop-otto"'
