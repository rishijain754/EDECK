#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"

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

OUT_BIN="/tmp/edeck_cpp_tests"
g++ -std=c++17 -O2 -Wall -Wextra \
  -I"$ROOT_DIR/sim/arduino_shim" \
  -I"$ROOT_DIR/stream_deck_pro_wifi" \
  -I"$ARDUINOJSON_INC" \
  "$SCRIPT_DIR/test_firmware.cpp" -o "$OUT_BIN"

"$OUT_BIN"
"$OUT_BIN" --golden | python3 "$ROOT_DIR/tests/validate_schema.py"
