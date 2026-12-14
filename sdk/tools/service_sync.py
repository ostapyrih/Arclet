"""Synchronize SDK settings, services and draft Store listing with the owner's project."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import threading
import time
from urllib import error, request

from project_sync import reconcile
from developer_cli import CredentialStore, DEFAULT_NETWORK, NoRedirect, origin

KEYS = ("matches", "runtime", "storage", "awards")


def flags(value):
    # Old local manifests may contain a cloud hint. Leave it on disk only.
    if isinstance(value, dict):
        value = {k:v for k,v in value.items() if k != 'cloud'}
    if not isinstance(value, dict) or any(k not in KEYS or type(v) is not bool for k, v in value.items()):
        raise ValueError("services must contain only boolean flags: " + ", ".join(KEYS))
    return value


def inferred(meta):
    defaults = {}
    if (meta.get('sessions') or meta.get('server') or
            any('match' in meta.get(group, {}).get('features', []) for group in ('uses', 'requires'))):
        defaults['matches'] = True
    if meta.get('server'):
        defaults['runtime'] = True
    if meta.get('achievements'):
        defaults['awards'] = True
    return defaults


def header(meta, directory):
    selected = {**inferred(meta), **flags(meta.get("services", {}))}
    with (Path(directory) / "arclet_services.h").open("w") as out:
        print("#pragma once", file=out)
        for key in KEYS:
            print(f"#define ARCLET_SERVICE_{key.upper()} {int(selected.get(key, False))}", file=out)


def merge(local, remote, previous, prefer=None):
    combined = {}
    for key in KEYS:
        a, b, old = local.get(key), remote.get(key), previous.get(key)
        if a is None:
            a = False if old is not None else b
        if b is None or a == b or b == old:
            value = a
        elif a == old:
            value = b
        elif prefer:
            value = a if prefer == 'local' else b
        else:
            raise ValueError(f"conflict on services.{key}; run arclet services with --prefer local or --prefer remote")
        if value is not None:
            combined[key] = value
    return combined


def replace(path, data, original=None):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
        tmp.write(data)
    staged = Path(tmp.name)
    try:
        if original is not None:
            staged.chmod(path.stat().st_mode & 0o777)
            if path.read_bytes() != original:
                raise ValueError("game.json changed during sync; retry")
        staged.replace(path)
    finally:
        staged.unlink(missing_ok=True)


class Project:
    def __init__(self, directory, base, token):
        self.path = Path(directory).resolve() / 'game.json'
        self.game = json.loads(self.path.read_bytes())['id']
        if not re.fullmatch('[a-z0-9][a-z0-9_-]{0,26}', self.game):
            raise ValueError('invalid game ID')
        self.url = origin(base) + '/api/v1/developer/services/' + self.game
        self.token = token
        key = hashlib.sha256((self.url + '\n' + str(self.path)).encode()).hexdigest()
        self.state = Path.home() / '.arclet' / 'services' / key

    def exchange(self, payload):
        req = request.Request(self.url, data=json.dumps(payload).encode(),
                              headers={'Content-Type': 'application/json', 'Authorization': 'Bearer ' + self.token})
        with request.build_opener(NoRedirect).open(req, timeout=5) as response:
            result = json.load(response)
        result['services'] = flags(result['services'])
        return result

    def sync(self, prefer=None):
        raw = self.path.read_bytes()
        meta = json.loads(raw)
        if meta.get('id') != self.game or self.path.is_symlink():
            raise ValueError('project changed or symlinked; reopen Studio')
        local = flags(meta.get('services', {}))
        state = json.loads(self.state.read_bytes()) if self.state.exists() else {}
        previous = flags(state.get('services', state))
        snapshot = self.exchange({})
        remote = snapshot['services']
        if 'manifest' not in snapshot or 'listing' not in snapshot:
            raise ValueError('Arclet Network needs the project sync update')
        result, draft, patch = reconcile(self, meta, snapshot, state.get('draft'), prefer)
        defaults = {k: v for k, v in inferred(result).items() if k not in remote and k not in previous}
        combined = merge({**defaults, **local}, remote, previous, prefer)
        if combined != local:
            result['services'] = {**meta.get('services', {}), **combined}
        if combined != remote or patch:
            if self.path.read_bytes() != raw:
                raise ValueError('game.json changed during sync; retry')
            self.exchange(dict(patch, revision=snapshot['revision'], services=combined))
        if result != meta:
            replace(self.path, (json.dumps(result, ensure_ascii=False, indent=2)+'\n').encode(), raw)
        new_state = dict(services=combined, draft=draft)
        if state != new_state:
            self.state.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            replace(self.state, json.dumps(new_state).encode())
        if combined != remote or patch or result != meta:
            print('Arclet project synced:', self.game, flush=True)
        return combined

    def watch(self):
        last = ''
        while True:
            time.sleep(4)
            try:
                self.sync()
                last = ''
            except (OSError, ValueError, KeyError) as exc:
                if str(exc) != last:
                    print('Arclet services:', exc, file=sys.stderr)
                    last = str(exc)
                if isinstance(exc, error.HTTPError) and exc.code in (401, 403, 404):
                    return


def automatic(directory, watch=False, base=None):
    if not (Path(directory) / 'game.json').is_file():
        return
    base = origin(base or os.getenv('ARCLET_NETWORK', DEFAULT_NETWORK))
    try:
        token = CredentialStore(base).read()
    except (ValueError, OSError):
        return
    if not token:
        return
    project = None
    try:
        project = Project(directory, base, token)
        project.sync()
    except (OSError, KeyError, ValueError) as exc:
        print('Arclet services:', exc, file=sys.stderr)
        if project is None or (isinstance(exc, error.HTTPError) and exc.code in (401, 403, 404)):
            return
    if watch:
        threading.Thread(target=project.watch, daemon=True).start()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory')
    parser.add_argument('--network', default=os.getenv('ARCLET_NETWORK', DEFAULT_NETWORK))
    parser.add_argument('--watch', action='store_true')
    parser.add_argument('--prefer', choices=['local', 'remote'])
    args = parser.parse_args()
    base = origin(args.network)
    token = CredentialStore(base).read()
    if not token:
        raise ValueError('run ./arclet login first')
    project = Project(args.directory, base, token)
    print(json.dumps(project.sync(args.prefer)))
    if args.watch:
        project.watch()


if __name__ == '__main__':
    try:
        main()
    except (KeyError, ValueError, OSError) as exc:
        sys.exit(f'Arclet services: {exc}')
    except KeyboardInterrupt:
        pass
