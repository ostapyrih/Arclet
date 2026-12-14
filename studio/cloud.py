"""Arclet Cloud archives and chunked transfer for the desktop simulator."""
from contextlib import contextmanager
from hashlib import sha512
from pathlib import Path
import shutil
import struct
import tempfile

CHUNK = 4096


def copy_record(source, sink, size):
    while size:
        block = source.read(min(size, 65536))
        if not block:
            raise ValueError("Incomplete save record")
        sink(block)
        size -= len(block)


@contextmanager
def snapshot(folder):
    files = sorted(folder.glob("*.bin"))
    with tempfile.TemporaryFile(dir=folder.parent) as archive:
        digest = sha512()

        def write(data):
            archive.write(data)
            digest.update(data)

        write(b"ARCS\x02" + struct.pack("<I", len(files)))
        for path in files:
            name = bytes.fromhex(path.stem)
            if not 1 <= len(name) <= 32 or b"\0" in name:
                raise ValueError("Invalid save name")
            with path.open("rb") as source:
                source.seek(0, 2)
                size = source.tell()
                source.seek(0)
                write(bytes([len(name)]) + name + struct.pack("<I", size))
                copy_record(source, write, size)
        size = archive.tell()
        archive.seek(0)
        yield archive, size, digest.hexdigest(), bool(files)


def unpack(archive, folder):
    def exact(size):
        data = archive.read(size)
        if len(data) != size:
            raise ValueError("Incomplete cloud save")
        return data

    header = exact(5)
    if header == b"ARCS\x02":
        count_size, length_size = 4, 4
    elif header == b"ARCS\x01":
        count_size, length_size = 1, 2
    else:
        raise ValueError("Invalid cloud save")
    for _ in range(int.from_bytes(exact(count_size), "little")):
        length = exact(1)[0]
        if not 1 <= length <= 32:
            raise ValueError("Invalid save name")
        name = exact(length)
        if b"\0" in name:
            raise ValueError("Invalid save name")
        size = int.from_bytes(exact(length_size), "little")
        with (folder / (name.hex() + ".bin")).open("xb") as f:
            copy_record(archive, f.write, size)
    if archive.read(1):
        raise ValueError("Trailing cloud save data")


class Cloud:
    def __init__(self, path, call):
        self.path, self.call = path, call
        path.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.index = path/"current"
        self.folder = path/"local"
        self.revision, self.prior = 0, ""
        if self.index.exists():
            name, rev, self.prior = self.index.read_text().split()
            self.folder = path/name
            self.revision = int(rev)
        self.folder.mkdir(exist_ok=True)

    def mark(self, revision, digest, folder):
        tmp = self.path/"next"
        tmp.write_text(f"{folder.name} {revision} {digest}")
        tmp.replace(self.index)
        self.folder, self.revision, self.prior = folder, revision, digest

    def before(self, choose=input):
        head = self.call("cloudHead")
        rev = head.get("next", 0)
        if not rev or rev == self.revision:
            return
        with snapshot(self.folder) as (archive, size, digest, present):
            if digest == head["value"]:
                self.mark(rev, digest, self.folder)
                return
            if digest != self.prior and (self.revision or present):
                decision = choose(f"Conflict with {head['code']} UTC. Keep local/cloud or cancel? ")
                if decision == "local":
                    self.send(archive, size, digest, rev)
                    return
                if decision != "cloud":
                    raise SystemExit("Both saves kept")
        with tempfile.TemporaryFile(dir=self.path) as archive:
            digest = sha512()
            while True:
                part = bytes.fromhex(self.call("cloudPart", job=rev, cursor=archive.tell()).get("value", ""))
                if len(part) > CHUNK:
                    raise ValueError("Invalid cloud chunk")
                archive.write(part)
                digest.update(part)
                if len(part) < CHUNK:
                    break
            if digest.hexdigest() != head["value"]:
                raise ValueError("Incomplete cloud download")
            archive.seek(0)
            stage = Path(tempfile.mkdtemp(dir=self.path))
            try:
                unpack(archive, stage)
                with snapshot(stage) as (_, _, local_digest, _):
                    self.mark(rev, local_digest, stage)
            except BaseException:
                shutil.rmtree(stage)
                raise

    def send(self, archive, size, digest, revision):
        token = self.call("cloudBegin", job=revision, cursor=size, text=digest)["next"]
        offset = 0
        while offset < size:
            block = archive.read(min(CHUNK, size-offset))
            if not block:
                raise ValueError("Incomplete local archive")
            reply = self.call("cloudPush", job=token, cursor=offset, operation=block.hex())
            offset += len(block)
            if reply.get("next") != offset:
                raise ValueError("Cloud did not accept the chunk")
        if self.call("cloudCommit", job=token).get("next") != token:
            raise ValueError("Cloud did not commit the archive")
        self.mark(token, digest, self.folder)

    def upload(self, revision=None):
        with snapshot(self.folder) as (archive, size, digest, present):
            if revision is None and (digest == self.prior or (not self.revision and not present)):
                return
            self.send(archive, size, digest, self.revision if revision is None else revision)
