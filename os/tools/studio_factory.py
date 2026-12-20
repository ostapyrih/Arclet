"""Download and verify the official Studio S3 factory without building an OS."""
import hashlib
import hmac
import io
import json
import os
from pathlib import Path
import re
import struct
import tempfile
from urllib.error import HTTPError
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, build_opener

_RELEASES = "https://github.com/ostapyrih/Arclet/releases/download"
_LEGACY_CHANNEL = f"{_RELEASES}/studio-s3/firmware.json"
_CHANNEL = "https://github.com/ostapyrih/Arclet/releases/latest/download/firmware-studio-s3.json"
_LAYOUT = "arclet_16mb_fs"
_CAPACITY = 16 << 20
_PART_OFFSET = 0x8000
_PARTS = (
    (1, 2, 0x9000, 0x5000, b"nvs"),
    (1, 0, 0xE000, 0x2000, b"otadata"),
    (0, 0x10, 0x10000, 0x300000, b"system_a"),
    (0, 0x11, 0x310000, 0x300000, b"system_b"),
    (1, 0x83, 0x610000, 0x9F0000, b"fs"),
)


def verify_signature(raw, envelope, project_key):
    # The existing ArcCert/ArcSignature format; Ed25519 itself is the library's.
    try:
        from cryptography.exceptions import InvalidSignature
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
    except ImportError as exc:
        raise ValueError("Install Python cryptography to verify the official Studio factory.") from exc
    signer = project_key
    if len(envelope) == 200:
        cert, envelope = envelope[:128], envelope[128:]
        if (cert[:8] != b"ARCC" + project_key[:4] or
                cert[40:64] != b"system".ljust(24, b"\0")):
            raise ValueError("Studio manifest certificate is not an official system certificate.")
        try:
            Ed25519PublicKey.from_public_bytes(project_key).verify(cert[64:], cert[:64])
        except InvalidSignature as exc:
            raise ValueError("Invalid Studio system certificate signature.") from exc
        signer = cert[8:40]
    if len(envelope) != 72 or envelope[:8] != b"ARSG" + signer[:4]:
        raise ValueError("Invalid Studio manifest signature envelope.")
    try:
        Ed25519PublicKey.from_public_bytes(signer).verify(envelope[8:], raw)
    except InvalidSignature as exc:
        raise ValueError("Invalid Studio manifest signature.") from exc


def verify_manifest(raw, envelope, project_key):
    verify_signature(raw, envelope, project_key)
    try:
        data = json.loads(raw)
        version = data["version"]
        entry = data["factory"]["studio-s3"]
        url, size, digest, partitions = (entry[key] for key in ("url", "size", "sha512", "partitions"))
        valid = (
            type(data["format"]) is int and data["format"] == 0
            and re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version)
            and url in (f"{_RELEASES}/v{version}/factory-studio-s3.bin",
                        f"{_RELEASES}/studio-s3-v{version}/factory-studio-s3.bin")
            and type(size) is int and 0x10000 < size <= _CAPACITY
            and isinstance(digest, str) and re.fullmatch(r"[0-9a-f]{128}", digest)
            and partitions == _LAYOUT
        )
    except (ValueError, KeyError, TypeError) as exc:
        raise ValueError("Invalid Studio release manifest.") from exc
    if not valid:
        raise ValueError("Studio manifest has unsupported factory metadata.")
    return url, size, digest


def _release_host(url):
    target = urlsplit(url)
    return (target.scheme == "https" and target.port in (None, 443) and
            not target.username and not target.password and target.hostname in (
                "github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"
            ))


class _ReleaseRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not _release_host(newurl):
            raise ValueError("Unexpected Studio GitHub download redirect.")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def download(url, limit):
    if not _release_host(url):
        raise ValueError("Unexpected Studio GitHub download destination.")
    with build_opener(_ReleaseRedirect()).open(url, timeout=30) as reply:
        payload = reply.read(limit + 1)
    if len(payload) > limit:
        raise ValueError("Studio download exceeds expected size.")
    return payload


def atomic_write(path, data):
    tmp = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, prefix=f".{path.name}.", delete=False) as out:
            tmp = Path(out.name)
            out.write(data)
            out.flush()
            os.fsync(out.fileno())
        os.replace(tmp, path)
    finally:
        if tmp is not None:
            tmp.unlink(missing_ok=True)


def check_layout(path, capacity=True):
    # OTA can replace either slot; never compare live contents to the factory.
    # Require the known partition table and flash size before attaching QEMU.
    with path.open("rb") as image:
        if capacity and os.fstat(image.fileno()).st_size != _CAPACITY:
            return False
        return _partition_table(image)


def _partition_table(image):
    image.seek(_PART_OFFSET)
    for expected in _PARTS:
        entry = image.read(32)
        if len(entry) != 32:
            return False
        magic, kind, subtype, offset, length, label, flags = struct.unpack("<HBBLL16sL", entry)
        if magic != 0x50AA or flags or (kind, subtype, offset, length, label.rstrip(b"\0")) != expected:
            return False
    return image.read(2) in (b"\xEB\xEB", b"\xFF\xFF")


def _verified(raw, size, digest):
    return len(raw) == size and hmac.compare_digest(hashlib.sha512(raw).hexdigest(), digest)


def official_factory(cache, key_path):
    # Fetch the signed channel pair on a first launch of each flash, not on
    # every boot. A content-addressed image cache is shared across profiles.
    channel = _CHANNEL
    try:
        manifest = download(channel, 64 << 10)
    except HTTPError as exc:
        # Prior to the first combined release the asset does not exist. Never
        # fall back on signature errors, malformed data or connectivity failures.
        if exc.code != 404:
            raise
        channel = _LEGACY_CHANNEL
        manifest = download(channel, 64 << 10)
    url, size, digest = verify_manifest(manifest, download(channel + ".sig", 200),
                                        bytes.fromhex(key_path.read_text().strip()))
    cache.mkdir(parents=True, exist_ok=True)
    asset = cache / f"{digest}.bin"
    if asset.is_file() and asset.stat().st_size == size:
        payload = asset.read_bytes()
        if _verified(payload, size, digest) and check_layout(asset, capacity=False):
            return payload
    payload = download(url, size)
    if not _verified(payload, size, digest):
        raise ValueError("Studio factory image size or SHA-512 does not match the signed manifest.")
    # Only a verified digest may be made visible to another launcher.
    if not _partition_table(io.BytesIO(payload)):
        raise ValueError("Studio factory image has the wrong partition layout.")
    atomic_write(asset, payload)
    return payload
