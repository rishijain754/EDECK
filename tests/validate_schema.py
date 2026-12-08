#!/usr/bin/env python3
"""Validate golden firmware + companion JSON messages against protocol/schema.json."""
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCHEMA = json.loads((ROOT / "protocol" / "schema.json").read_text())
DEFS = SCHEMA["$defs"]

# Golden samples representing Rust companion ServerMessage payloads
RUST_GOLDEN = [
    {"type": "mode_change", "mode": "mixer", "manual": False,
     "enc1": {"id": "master", "label": "Master", "value": 0, "muted": False, "icon": "speaker"},
     "enc2": {"id": "mic", "label": "Microphone", "value": 50, "muted": True, "icon": "mic"},
     "mixer_index": 0, "mixer_count": 2},
    {"type": "vol_update", "channel": 1, "value": 42, "muted": False, "app": "Master", "icon": "speaker"},
    {"type": "mixer_list", "mixers": [{"id": "master", "name": "Master", "value": 42, "muted": False, "icon": "speaker"}], "active_index": 0},
    {"type": "slot_config", "mode": "custom", "slot": 1, "label": "Browser", "bitmap": "AAAA"},
    {"type": "display_cfg", "theme": "minimal", "layout1": "h_slider", "layout2": "v_bar",
     "invert1": False, "invert2": True, "overlay_ms": 1500, "dim_sec": 45, "off_sec": 180, "pixel_shift": True},
    {"type": "input_cfg", "debounce_ms": 20, "long_ms": 600, "dbl_ms": 300,
     "enc1_step": 2, "enc2_step": 2, "enc1_invert": False, "enc2_invert": False, "enc_accel": True},
    {"type": "pong"},
]

def validate_obj(obj: dict) -> None:
    msg_type = obj.get("type")
    assert msg_type in DEFS, f"Unknown message type: {msg_type}"
    defn = DEFS[msg_type]
    for req in defn.get("required", []):
        assert req in obj, f"{msg_type}: missing required field {req}"
    if defn.get("additionalProperties") is False:
        allowed = set(defn["properties"].keys())
        extra = set(obj.keys()) - allowed
        assert not extra, f"{msg_type}: unexpected fields {extra}"

def main() -> int:
    samples = list(RUST_GOLDEN)
    for line in sys.stdin:
        line = line.strip()
        if line.startswith("GOLDEN_JSON:"):
            samples.append(json.loads(line[len("GOLDEN_JSON:"):]))
    for s in samples:
        validate_obj(s)
    print(f"Schema validation PASSED ({len(samples)} messages)")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
