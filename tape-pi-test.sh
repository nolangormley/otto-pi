#!/bin/bash
# Tape recorder test on the Pi 2B. Run on the Pi from the folder holding otto-armhf-tape.
# Uses a fresh folder ~/otto-tape (copies resources from ~/otto-pi2), drives OTTO through --dev-console.
set -u
DIR=~/otto-tape
mkdir -p "$DIR"
cp otto-armhf-tape "$DIR/otto" && chmod +x "$DIR/otto"
[ -d "$DIR/resources" ] || cp -r ~/otto-pi2/resources "$DIR/"
rm -rf "$DIR/data" && cp -r ~/otto-pi2/data "$DIR/data"
cd "$DIR"
echo "== throttled: $(vcgencmd get_throttled)"
if [ -e /dev/fb1 ]; then export OTTO_FBDEV=/dev/fb1; else export OTTO_FBDEV=none; fi
echo "== fbdev: $OTTO_FBDEV"
DEV='-o /AudioDriver/output_device="hw:snd_rpi_justboom_dac,0"'

notes() { for n in "$@"; do echo "press $n"; sleep 0.35; echo "release $n"; done; }

script1() {
  sleep 6
  echo "key looper"
  echo "key record"            # record track 1 from 0:00
  notes seq0 seq4 seq7 seq4 seq0 seq4 seq7 seq9
  echo "press shift"; echo "key green_enc_click"; echo "release shift"   # close the loop (~2.8 s)
  notes seq2 seq5 seq9 seq5     # overdub pass on track 1
  echo "key record"            # punch out, keep playing
  echo "key green_enc_click"   # arm track 2
  echo "key record"
  notes seq11 seq12 seq11 seq9 seq7 seq9 seq11 seq12
  echo "key record"
  echo "enc blue -20"; echo "enc green -10"
  sleep 20                      # just play the loop (CPU sample taken here)
  echo "key play"               # stop
  sleep 4                       # saver writes 2 s after recording stops
  echo quit
}

echo "== run 1: record + loop + overdub"
( script1 ) | ./otto --dev-console $DEV > run1.log 2>&1 &
sleep 22
PID=$(pgrep -f "^./otto --dev-console" | head -1)
echo "== CPU per thread while the 2-track loop plays (pid $PID):"
top -H -b -n 3 -d 2 -p "$PID" | awk '/PID USER/{n++} n==3' | head -12
echo "== RSS: $(ps -o rss= -p "$PID") kB"
wait
echo "== run 1 log (tape + underruns):"
grep -E "tape|nderrun|rror" run1.log | grep -v "format not supported" | tail -20
echo "== underruns: $(grep -c nderrun run1.log)"
ls -la data/tape; cat data/tape/tape.json

echo "== run 2: reload and play"
( sleep 6; echo "key looper"; echo "key play"; sleep 8; echo "key play"; echo quit ) | ./otto --dev-console $DEV > run2.log 2>&1
grep -E "tape|nderrun" run2.log | tail -8
echo "== underruns: $(grep -c nderrun run2.log)"
echo "== done"
