"""Generate a firmware-private header in the build directory."""
import json
from pathlib import Path
import sys


def literal(value):
    # Use byte escapes so SSIDs are identical across host source encodings.
    return '"' + ''.join(f'\\x{b:02x}' for b in value.encode("utf-8")) + '"'


source, output = map(Path, sys.argv[1:])
values = dict(ssid="", password="", relay_url="", device_id="", device_token="", ca_pem="")
config = {}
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
ntp_server = config.get("ntp_server", "pool.ntp.org")
if not isinstance(ntp_server, str) or not ntp_server or any(c.isspace() for c in ntp_server):
    raise ValueError("ntp_server must be a server hostname or address")
values["ntp_server"] = ntp_server
data = ["#pragma once"]
data.extend(f"#define ANTENNA_{key.upper()} {literal(value)}" for key, value in values.items())
output.write_text("\n".join(data) + "\n", encoding="ascii")
