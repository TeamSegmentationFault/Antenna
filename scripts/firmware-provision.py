"""Generate a firmware-private header in the build directory."""
import json
from pathlib import Path
import sys
import time


def literal(value):
    # Use byte escapes so SSIDs are identical across host source encodings.
    return '"' + ''.join(f'\\x{b:02x}' for b in value.encode("utf-8")) + '"'


source, output = map(Path, sys.argv[1:])
values = dict(ssid="", password="", relay_url="", device_id="", device_token="", ca_pem="")
if source.exists():
    config = json.loads(source.read_text(encoding="utf-8-sig"))
    for key in values.keys() - {"ca_pem"}:
        value = config[key]
        if not isinstance(value, str) or not value or any(ord(c) < 32 for c in value):
            raise ValueError(f"Invalid {key}")
        values[key] = value
    if len(values["ssid"].encode()) > 32 or len(values["password"].encode()) > 63:
        raise ValueError("Wi-Fi credential exceeds the station field length")
    if not values["relay_url"].startswith("wss://"):
        raise ValueError("relay_url must use wss://")
    values["ca_pem"] = (source.parent / config["ca_file"]).read_text(encoding="ascii")
    if "-----BEGIN CERTIFICATE-----" not in values["ca_pem"]:
        raise ValueError("ca_file must contain a PEM certificate")
data = ["#pragma once", f"#define ANTENNA_BUILD_TIME {int(time.time())}LL"]
data.extend(f"#define ANTENNA_{key.upper()} {literal(value)}" for key, value in values.items())
output.write_text("\n".join(data) + "\n", encoding="ascii")
