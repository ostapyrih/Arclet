"""Arclet Cloud. Each download is staged in a fresh directory before switching."""
from hashlib import sha512
from pathlib import Path
import tempfile


def pack(folder):
    files = sorted(folder.glob("*.bin"))
    out = bytearray(b"ARCS\x01") + bytes([len(files)])
    used = 0
    for f in files:
        name = bytes.fromhex(f.stem)
        data = f.read_bytes()
        used += len(data)
        if not 1 <= len(name) <= 32 or used > 4096:
            raise ValueError("Invalid record or save too large")
        out += bytes([len(name)]) + name + len(data).to_bytes(2,"little") + data
    return bytes(out)


def unpack(blob, folder):
    if blob[:5] != b"ARCS\x01":
        raise ValueError("Invalid cloud save")
    at = 6
    for _ in range(blob[5]):
        n = blob[at]
        name = blob[at+1:at+1+n]
        size = int.from_bytes(blob[at+1+n:at+3+n],"little")
        at += n+3
        with (folder / (name.hex()+".bin")).open("xb") as f:
            f.write(blob[at:at+size])
        at += size
    if at != len(blob):
        raise ValueError("Incomplete cloud save")
    pack(folder)


class Cloud:
    def __init__(self, path, call):
        self.path, self.call = path, call
        path.mkdir(mode=0o700,parents=True,exist_ok=True)
        self.index = path/"current"
        self.folder = path/"local"
        self.revision, self.prior = 0, ""
        if self.index.exists():
            name, rev, self.prior = self.index.read_text().split()
            self.folder = path/name
            self.revision = int(rev)
        self.folder.mkdir(exist_ok=True)

    def mark(self, revision):
        self.revision = revision
        self.prior = sha512(pack(self.folder)).hexdigest()
        tmp = self.path/"next"
        tmp.write_text(f"{self.folder.name} {revision} {self.prior}")
        tmp.replace(self.index)

    def before(self, choose=input):
        head = self.call("cloudHead")
        rev = head.get("next",0)
        if not rev or rev == self.revision:
            return
        local = pack(self.folder)
        digest = sha512(local).hexdigest()
        if digest == head["value"]:
            self.mark(rev)
            return
        if digest != self.prior and (self.revision or local[5]):
            decision = choose(f"Conflict with {head['code']} UTC. Keep local/cloud or cancel? ")
            if decision == "local":
                self.upload(rev)
                return
            if decision != "cloud":
                raise SystemExit("Both saves kept")
        blob = bytearray()
        while len(blob) <= 13027:
            part = bytes.fromhex(self.call("cloudPart",job=rev,cursor=len(blob)).get("value",""))
            blob += part
            if len(part)<512:
                break
        if sha512(blob).hexdigest() != head["value"]:
            raise ValueError("Incomplete cloud download")
        stage = Path(tempfile.mkdtemp(dir=self.path))
        unpack(blob,stage)
        self.folder = stage
        self.mark(rev)

    def upload(self, revision=None):
        data = pack(self.folder)
        digest = sha512(data).hexdigest()
        if revision is None and (digest == self.prior or (not self.revision and not data[5])):
            return
        result = self.call("cloudPut",operation=data.hex(),text=digest,
                           job=self.revision if revision is None else revision)
        self.mark(result["next"])
