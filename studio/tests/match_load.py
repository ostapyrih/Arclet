"""Measure two-player rooms on disposable local Compose after online_match setup."""
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha512
import hmac
import socket
import struct
import sys
import time

from online_match import account, match, base


class Client:
    def __init__(self, ticket):
        self.key = bytes.fromhex(ticket)
        self.id = sha512(self.key).digest()[:8]
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.connect(("127.0.0.1", 8788))
        self.sock.settimeout(2)
        self.sequence = self.total = 0

    def send(self, kind, data=b""):
        self.sequence += 1
        body = struct.pack("<8sIBBB", self.id, self.sequence, kind, 0, 0) + data
        self.total += self.sock.send(body + hmac.digest(self.key, body, "sha512")[:16])

    def receive(self, kind, data=None):
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            b = self.sock.recv(512)
            self.total += len(b)
            assert b[:8] == self.id and hmac.compare_digest(b[-16:], hmac.digest(self.key, b[:-16], "sha512")[:16])
            if b[12] == kind + 128 and (data is None or b[15:-16] == data):
                return b
        raise TimeoutError("missing game reply")


def measure(mode, barrier, registrations):
    with registrations:
        users = [account(), account()]
    room = dict(game="online-race", version=256) if mode == "wasm" else dict(game="tap-race", version=512)

    def call(i, action, **kwargs):
        return match.api(base, "lobby", dict(users[i], **room, action=action, **kwargs))

    room["code"] = call(0, "create")["lobby"]["code"]
    call(1, "join")
    call(0, "ready")
    call(1, "ready")
    call(0, "start")
    barrier.wait(timeout=45)
    a, b = [Client(call(i, "ticket", operation=mode)["ticket"]) for i in range(2)]
    try:
        for c in (a, b):
            c.send(1)
            c.receive(1)
        barrier.wait(timeout=10)
        latency = []
        start = time.monotonic()
        for i in range(1, 21):
            t = time.monotonic()
            a.send(2, bytes([i]))
            if mode == "wasm":
                snapshot = bytes([i, 0, 0, 0, int(i == 20)])
                b.receive(2, snapshot)
                a.receive(2, snapshot)
            else:
                b.receive(2, bytes([i]))
            latency.append(1000 * (time.monotonic() - t))
            time.sleep(max(0, start + i * .2 - time.monotonic()))
        return latency, (a.total + b.total) / (time.monotonic() - start)
    finally:
        for c in (a, b):
            c.send(3)
            c.sock.close()


if __name__ == "__main__":
    from threading import Barrier, Semaphore
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 4
    for mode in ("relay", "wasm"):
        gate = Barrier(count)
        registrations = Semaphore(3)
        with ThreadPoolExecutor(count) as pool:
            results = list(pool.map(lambda _: measure(mode, gate, registrations), range(count)))
        samples = sorted(t for times, _ in results for t in times)
        print(mode, count, "rooms, p95 %.2f ms, %.0f UDP payload B/s per room" %
              (samples[int(.95 * len(samples))-1], sum(n for _, n in results)/count), flush=True)
