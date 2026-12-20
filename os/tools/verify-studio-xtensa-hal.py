#!/usr/bin/env python3
"""Verify the current Studio S3 source-built archive actually used by the app's linker."""
import argparse, hashlib, json, re, subprocess as sp
from pathlib import Path
p=argparse.ArgumentParser()
for n in ('map','elf','ar','readelf','archive'):
    p.add_argument('--'+n,required=True,type=Path)
a=p.parse_args()
sha=lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
archive=a.archive.resolve()
expected={'windowspill_asm.o','state_asm--restore_extra_nw.o','state_asm--save_extra_nw.o','int_asm--set_intclear.o','interrupts--intlevel.o'}
members=sp.check_output([a.ar,'t',archive],text=True).splitlines()
if len(members)!=5 or set(members)!=expected or sha(archive)!='ec695bcf41b70c6864b2f151382301eea2161b0ef4f8957dc1f17166a5f3b35c': raise ValueError('unexpected source-built HAL')
elf_sections=sp.check_output([a.readelf,'-W','-S',a.elf],text=True)
ranges=[]
for line in elf_sections.splitlines():
    m=re.match(r'^\s*\[\s*\d+\]\s+\S+\s+\S+\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+[0-9a-f]+\s+(\S+)',line)
    if m and 'A' in m[3] and int(m[2],16)>0:
        ranges.append((int(m[1],16), int(m[1],16)+int(m[2],16)))
if not ranges:raise ValueError('missing allocated ELF sections')
t=a.map.read_text().split('\nLinker script and memory map\n')
if len(t)!=2:raise ValueError('input is not a GNU link map')
pat=r'(\S*libxt_hal\.a)\(([^)]+)\)'
seen={}
for path,member in re.findall('^'+pat+'$',t[0].split('Discarded input sections')[0],re.M):
    if Path(path).resolve()!=archive:raise ValueError('link selected a different HAL')
    seen[member]=0
if set(seen)!=expected:raise ValueError(f'Selected HAL members differ: {sorted(seen)}')
for line in t[1].split('Cross Reference Table')[0].splitlines():
    m=re.search(r'(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+'+pat+'$',line)
    if not m:continue
    addr,size=int(m[1],16),int(m[2],16)
    if not size or not any(lo<=addr and addr+size<=hi for lo,hi in ranges):continue
    if Path(m[3]).resolve()!=archive or m[4] not in seen: raise ValueError('allocated bytes from unexpected HAL')
    seen[m[4]]+=size
if not any(seen.values()):raise ValueError('no live HAL detected')
print(json.dumps({'type':'arclet-studio-s3-open-hal-closure-v1','upstream':'b014610edd0096a0fbba4adbbbe124aa0d4a9158','archive_sha256':sha(archive),'app_elf_sha256':sha(a.elf),'map_sha256':sha(a.map),'selected_members_allocated_bytes':seen},sort_keys=True, indent=2))
