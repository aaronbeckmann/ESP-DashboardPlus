#!/usr/bin/env python3
"""Generate self-signed TLS certificate for ESP Dashboard HTTPS/WSS server.

Usage: gen_cert.py <certs_dir>

Skips generation if server.crt and server.key already exist in certs_dir.
Tries Python 'cryptography' library first; falls back to shelling out to openssl.
"""
import sys
import os
import subprocess
from pathlib import Path


def _generate_with_cryptography(cert_path: Path, key_path: Path) -> None:
    from cryptography import x509
    from cryptography.x509.oid import NameOID
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import rsa
    import datetime

    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)

    name = x509.Name([
        x509.NameAttribute(NameOID.COMMON_NAME, "esp-dashboard.local"),
        x509.NameAttribute(NameOID.ORGANIZATION_NAME, "ESP Dashboard"),
    ])

    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (
        x509.CertificateBuilder()
        .subject_name(name)
        .issuer_name(name)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now)
        .not_valid_after(now + datetime.timedelta(days=3650))
        .add_extension(x509.BasicConstraints(ca=True, path_length=None), critical=True)
        .sign(key, hashes.SHA256())
    )

    cert_path.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    key_path.write_bytes(key.private_bytes(
        serialization.Encoding.PEM,
        serialization.PrivateFormat.TraditionalOpenSSL,
        serialization.NoEncryption(),
    ))


def _generate_with_openssl(cert_path: Path, key_path: Path) -> None:
    import subprocess
    subprocess.run([
        "openssl", "req", "-x509", "-newkey", "rsa:2048",
        "-keyout", str(key_path), "-out", str(cert_path),
        "-days", "3650", "-nodes",
        "-subj", "/CN=esp-dashboard.local/O=ESP Dashboard",
    ], check=True, capture_output=True)


def main() -> int:
    certs_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent.parent / "certs"
    cert_path = certs_dir / "server.crt"
    key_path  = certs_dir / "server.key"

    if cert_path.exists() and key_path.exists():
        print(f"[gen_cert] Certificates already present — skipping generation")
        return 0

    certs_dir.mkdir(parents=True, exist_ok=True)

    try:
        _generate_with_cryptography(cert_path, key_path)
        print(f"[gen_cert] Generated via 'cryptography' library: {cert_path}")
        return 0
    except ImportError:
        pass

    try:
        _generate_with_openssl(cert_path, key_path)
        print(f"[gen_cert] Generated via openssl: {cert_path}")
        return 0
    except subprocess.CalledProcessError as exc:
        detail = exc.stderr.decode(errors="replace") if exc.stderr else str(exc)
        print(f"[gen_cert] ERROR: openssl failed: {detail}", file=sys.stderr)
        print("[gen_cert] Install 'cryptography' (pip install cryptography) or ensure openssl is working",
              file=sys.stderr)
        return 1
    except FileNotFoundError:
        print("[gen_cert] ERROR: openssl not found on PATH", file=sys.stderr)
        print("[gen_cert] Install 'cryptography' (pip install cryptography) or add 'openssl' to PATH",
              file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
