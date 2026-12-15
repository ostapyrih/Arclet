"""Merge public SDK metadata and content-addressed draft Store images."""
import hashlib
from pathlib import Path
import re
from urllib import request

from developer_cli import NoRedirect

FIELDS = ('sessions', 'world', 'server', 'achievements', 'requires', 'uses',
          'display', 'net', 'ram', 'ram_wanted', 'version', 'min_system', 'author',
          'genre', 'license', 'source_url', 'per_arch_download', 'type')
TEXT = ('name', 'description')
IMAGE = re.compile(r'[a-f0-9]{128}\.(png|jpeg)')
LIMIT = 1 << 20


def combine(local, remote, old, prefer=None, field='game.json'):
    if local == remote or remote == old:
        return local
    if local == old:
        return remote
    if isinstance(local, dict) and isinstance(remote, dict) and (old is None or isinstance(old, dict)):
        old = old or {}
        result = {}
        for key in sorted(local.keys() | remote.keys() | old.keys()):
            v = combine(local.get(key), remote.get(key), old.get(key), prefer, field+'.'+key)
            if v is not None:
                result[key] = v
        return result
    if prefer:
        return local if prefer == 'local' else remote
    raise ValueError(f'conflict on {field}; compare drafts and use --prefer local or --prefer remote')


def image_key(blob):
    if blob.startswith(b'\x89PNG\r\n\x1a\n'):
        ext = '.png'
    elif blob.startswith(b'\xff\xd8\xff'):
        ext = '.jpeg'
    else:
        raise ValueError('Store images must be PNG or JPEG')
    return hashlib.sha512(blob).hexdigest()+ext


class Images:
    def __init__(self, project):
        self.root = project.path.parent
        self.url = project.url.replace('/developer/services/', '/developer/assets/') + '/'
        self.token = project.token
        self.files = {}

    def read(self, rel):
        if not isinstance(rel, str) or Path(rel).is_absolute():
            raise ValueError('expected a project-relative image')
        path = (self.root/rel).resolve()
        if self.root not in path.parents or path.suffix.lower() not in ('.png','.jpg','.jpeg') or not path.is_file():
            raise ValueError(f'invalid Store image inside project: {rel}')
        with path.open('rb') as f:
            blob = f.read(LIMIT+1)
        if len(blob)>LIMIT:
            raise ValueError(f'{rel} exceeds 1 MiB')
        key = image_key(blob)
        self.files[key] = (rel, blob)
        return key

    def transfer(self, key, blob=None):
        req = request.Request(self.url+key, data=blob, headers={
            'Authorization':'Bearer '+self.token, 'Content-Type':'application/octet-stream'})
        with request.build_opener(NoRedirect).open(req, timeout=30) as r:
            return r.read(LIMIT+1)

    def download(self, key):
        if not IMAGE.fullmatch(key):
            raise ValueError('invalid asset key')
        if key in self.files:
            return self.files[key][0]
        folder = self.root/'store-media'
        if folder.is_symlink():
            raise ValueError('store-media must be a local directory')
        folder.mkdir(exist_ok=True)
        path = folder/key
        if path.is_symlink():
            raise ValueError('invalid managed image')
        if not path.exists():
            blob = self.transfer(key)
            if len(blob)>LIMIT or image_key(blob)!=key:
                raise ValueError('image checksum mismatch')
            with path.open('xb') as f:
                f.write(blob)
        rel = path.relative_to(self.root).as_posix()
        if self.read(rel)!=key:
            raise ValueError(f'modified local image: {rel}')
        return rel


def texts(meta):
    return {field:{lang:value for lang,value in meta.get(field,{}).items()
                   if lang in ('en','uk') and value} for field in TEXT}


def media(assets):
    values = {}
    if assets.get('cover'):
        values['cover'] = assets['cover']
    if assets.get('icon'):
        values['icon'] = assets['icon']
    screens = [assets[k] for k in sorted(assets) if k.startswith('screen')]
    if screens:
        values['screenshots'] = screens
    return values


def reconcile(project, meta, snapshot, previous, prefer):
    images = Images(project)
    game = {k:meta[k] for k in FIELDS if k in meta}
    listing = snapshot['listing']
    assets = listing['assets']
    local = dict(manifest=game, text=texts(meta), media={})
    unsupported = str(meta.get('cover','')).lower().endswith(('.svg','.webp'))
    if meta.get('cover') and not unsupported:
        local['media']['cover'] = images.read(meta['cover'])
    if meta.get('icon'):
        local['media']['icon'] = images.read(meta['icon'])
    if meta.get('screenshots'):
        screens = meta['screenshots']
        if not isinstance(screens,list) or len(screens)>6:
            raise ValueError('screenshots must list up to six project images')
        local['media']['screenshots'] = [images.read(rel) for rel in screens]
    remote = dict(manifest=snapshot['manifest'], text=texts(listing), media=media(assets))
    if unsupported and remote['media'].get('cover'):
        raise ValueError('convert the local cover to PNG or JPEG before syncing the Store cover')
    merged = combine(local,remote,previous,prefer)
    result = dict(meta)
    for k in FIELDS:
        if k not in merged['manifest']:
            result.pop(k,None)
        else:
            result[k] = merged['manifest'][k]
    for k in TEXT:
        obj = {lang:v for lang,v in meta.get(k,{}).items() if lang not in ('en','uk')}
        obj.update(merged['text'].get(k,{}))
        if obj:
            result[k] = obj
        else:
            result.pop(k,None)
    for lang,limit in [('en',31),('uk',47)]:
        if len(result.get('name',{}).get(lang,'').encode())>limit:
            raise ValueError(f'name.{lang} exceeds the SDK limit of {limit} bytes')
    if merged['media']!=local['media']:
        for k in ('cover','icon','screenshots'):
            if k=='cover' and unsupported:
                continue
            value = merged['media'].get(k)
            if value:
                result[k] = images.download(value) if k in ('cover','icon') else [images.download(v) for v in value]
            else:
                result.pop(k,None)
    payload = {}
    if merged['manifest']!=remote['manifest']:
        payload['manifest'] = merged['manifest']
    if merged['media']!=remote['media'] or merged['text']!=remote['text']:
        refs = {f'screen{i}':key for i,key in enumerate(merged['media'].get('screenshots',[]),1)}
        if 'cover' in merged['media']:
            refs['cover'] = merged['media']['cover']
        if 'icon' in merged['media']:
            refs['icon'] = merged['media']['icon']
        staged = set(assets.values())
        for slot,key in refs.items():
            if key not in staged:
                if images.transfer(slot,images.files[key][1]).decode()!=key:
                    raise ValueError('unexpected staged image digest')
                staged.add(key)
        payload['listing'] = dict(texts(result),assets=refs)
    return result, merged, payload
