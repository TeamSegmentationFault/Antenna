"""Provision a private LAN demo and package the downloadable module SDK."""
import argparse
import datetime as dt
import getpass
import ipaddress
import json
import os
from pathlib import Path
import secrets
import shutil
import zipfile

ROOT = Path(__file__).resolve().parents[1]
RUN = ROOT / ".local/run"
SKILL = ROOT / "skills/platform/antenna-s3-build@2"


def package_sdk():
    old = ROOT / "skills/platform/antenna-s3-build@1/antenna-sdk.zip"
    old.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(ROOT / "sdk-archive/antenna-sdk-v1.zip", old.with_suffix(".tmp"))
    old.with_suffix(".tmp").replace(old)
    source = ROOT / "sdk"
    if not (source / "build.py").is_file():
        raise SystemExit("The SDK source is missing.")
    archive = SKILL / "antenna-sdk.zip"
    archive.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(archive.with_suffix(".tmp"), "w", zipfile.ZIP_DEFLATED) as out:
        license_entry = zipfile.ZipInfo("LICENSE", (2020, 1, 1, 0, 0, 0))
        out.writestr(license_entry, (ROOT / "LICENSE").read_bytes(), compress_type=zipfile.ZIP_DEFLATED)
        for path in sorted(source.rglob("*")):
            parts = path.relative_to(source).parts
            if path.is_file() and not {"build", "__pycache__", ".native"}.intersection(parts):
                entry = zipfile.ZipInfo("/".join(parts), (2020, 1, 1, 0, 0, 0))
                data = path.read_bytes()
                if path.suffix in {".h", ".c", ".py", ".md", ".def", ".json"}:
                    data = data.replace(b"\r\n", b"\n")
                out.writestr(entry, data, compress_type=zipfile.ZIP_DEFLATED)
    archive.with_suffix(".tmp").replace(archive)
    print(f"Packaged {archive.relative_to(ROOT)}")


def write_key(path, key):
    from cryptography.hazmat.primitives import serialization

    path.write_bytes(key.private_bytes(serialization.Encoding.PEM,
                                       serialization.PrivateFormat.PKCS8,
                                       serialization.NoEncryption()))
    path.chmod(0o600)


def issue_certificates(ip):
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

    now = dt.datetime.now(dt.timezone.utc)
    path = RUN / "ca.pem"
    key_path = RUN / "ca-key.pem"
    ca = None
    if path.exists():
        existing = x509.load_pem_x509_certificate(path.read_bytes())
        ca_key = serialization.load_pem_private_key(key_path.read_bytes(), None)
        if any(isinstance(ext.value, x509.SubjectKeyIdentifier) for ext in existing.extensions):
            ca = existing
    else:
        ca_key = ec.generate_private_key(ec.SECP256R1())
        write_key(key_path, ca_key)
    if ca is None:
        name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Antenna LAN CA")])
        ca = (x509.CertificateBuilder().subject_name(name).issuer_name(name)
              .public_key(ca_key.public_key()).serial_number(x509.random_serial_number())
              .not_valid_before(now - dt.timedelta(days=1)).not_valid_after(now + dt.timedelta(days=3650))
              .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
              .add_extension(x509.SubjectKeyIdentifier.from_public_key(ca_key.public_key()), critical=False)
              .add_extension(x509.KeyUsage(False, False, False, False, False, True, True, False, False), critical=True)
              .sign(ca_key, hashes.SHA256()))
        path.write_bytes(ca.public_bytes(serialization.Encoding.PEM))
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, str(ip))])
    names = [x509.IPAddress(ip), x509.IPAddress(ipaddress.ip_address("127.0.0.1")), x509.DNSName("localhost")]
    server = (x509.CertificateBuilder().subject_name(name).issuer_name(ca.subject)
              .public_key(key.public_key()).serial_number(x509.random_serial_number())
              .not_valid_before(now - dt.timedelta(days=1)).not_valid_after(now + dt.timedelta(days=365))
              .add_extension(x509.SubjectAlternativeName(names), critical=False)
              .add_extension(x509.AuthorityKeyIdentifier.from_issuer_public_key(ca_key.public_key()), critical=False)
              .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False)
              .add_extension(x509.KeyUsage(True, False, False, False, False, False, False, False, False), critical=True)
              .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
              .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False)
              .sign(ca_key, hashes.SHA256()))
    write_key(RUN / "server-key.pem", key)
    (RUN / "server.pem").write_bytes(server.public_bytes(serialization.Encoding.PEM))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ip", type=ipaddress.IPv4Address)
    parser.add_argument("--ssid")
    parser.add_argument("--package-only", action="store_true")
    parser.add_argument("--provision-only", action="store_true")
    args = parser.parse_args()
    if not args.package_only:
        if not args.ip or not args.ssid:
            parser.error("--ip and --ssid are required to provision")
        RUN.mkdir(parents=True, exist_ok=True)
        env_file = RUN / "relay.json"
        env = json.loads(env_file.read_text()) if env_file.exists() else {}
        for key in ["DEVICE_TOKEN", "AGENT_TOKEN", "WEBHOOK_TOKEN"]:
            env.setdefault("ANTENNA_" + key, secrets.token_urlsafe(32))
        issue_certificates(args.ip)
        env.update(ANTENNA_LISTEN=":8443", ANTENNA_BASE_URL=f"https://{args.ip}:8443",
                   ANTENNA_DEVICE_ID="board-demo", ANTENNA_TLS_CERT=str(RUN / "server.pem"),
                   ANTENNA_TLS_KEY=str(RUN / "server-key.pem"), ANTENNA_DATA_DIR=str(RUN / "data"),
                   ANTENNA_SKILLS_DIR=str(ROOT / "skills"), ANTENNA_WEBHOOK_URL="http://127.0.0.1:8181/events")
        provision = dict(ssid=args.ssid, password=os.environ.get("ANTENNA_WIFI_PASSWORD") or getpass.getpass("Hotspot password: "),
                         device_id=env["ANTENNA_DEVICE_ID"], device_token=env["ANTENNA_DEVICE_TOKEN"],
                         relay_url=f"wss://{args.ip}:8443/v1/device/ws", ca_file=str(RUN / "ca.pem"))
        for file, data in [(env_file, env), (RUN / "provision.json", provision)]:
            file.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
            file.chmod(0o600)
        print("Created local provisioning and TLS configuration.")
    if not args.provision_only:
        package_sdk()


if __name__ == "__main__":
    main()

