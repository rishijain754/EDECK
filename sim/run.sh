#!/usr/bin/env bash
set -euo pipefail

# Host-side simulator for EDECK firmware protocol + device_logic.
# Prerequisites: g++ (C++17) and ArduinoJson v7 headers.
# Override ARDUINOJSON_INC if ArduinoJson.h is installed elsewhere.

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

ARDUINOJSON_INC="${ARDUINOJSON_INC:-}"
if [[ -z "$ARDUINOJSON_INC" ]]; then
  for cand in \
    "$HOME/Documents/Arduino/libraries/ArduinoJson/src" \
    "/usr/local/include" \
    "/opt/homebrew/include"; do
    if [[ -f "$cand/ArduinoJson.h" ]]; then
      ARDUINOJSON_INC="$cand"
      break
    fi
  done
fi

if [[ -z "$ARDUINOJSON_INC" || ! -f "$ARDUINOJSON_INC/ArduinoJson.h" ]]; then
  echo "Error: ArduinoJson.h not found. Set ARDUINOJSON_INC=/path/to/ArduinoJson/src" >&2
  exit 2
fi

OUT_BIN="/tmp/edeck_sim"
g++ -std=c++17 -O2 -Wall -Wextra \
  -I"$SCRIPT_DIR/arduino_shim" \
  -I"$ROOT_DIR/stream_deck_pro_wifi" \
  -I"$ARDUINOJSON_INC" \
  "$SCRIPT_DIR/sim.cpp" -o "$OUT_BIN"

"$OUT_BIN"
