#!/usr/bin/env python3
"""Build a fresh five-member MIT Xtensa HAL archive for the Studio S3 virtual device only."""
import argparse, hashlib, os, re, subprocess as sp, tempfile
from pathlib import Path
p=argparse.ArgumentParser()
for n in ('upstream','idf','bin','output'):
    p.add_argument('--'+n,required=True,type=Path)
a=p.parse_args()
a.upstream=a.upstream.resolve(); a.idf=a.idf.resolve(); a.bin=a.bin.resolve(); a.output=a.output.absolute()
def run(cmd, **kw): return sp.check_output(list(map(str,cmd)),**kw)
def file_at(src): return run(['git','-C',a.upstream,'show',pin+':'+src])
pin='b014610edd0096a0fbba4adbbbe124aa0d4a9158'
members={'int_asm--set_intclear':('int_asm.S','set_intclear'),'interrupts--intlevel':('interrupts.c','intlevel'),'state_asm--restore_extra_nw':('state_asm.S','restore_extra_nw'),'state_asm--save_extra_nw':('state_asm.S','save_extra_nw'),'windowspill_asm':('windowspill_asm.S',None)}
def tool(name): return a.bin/('xtensa-esp32s3-elf-'+name)
assert run([tool('gcc'),'-dumpfullversion']).strip()==b'15.2.0'
with tempfile.TemporaryDirectory() as td:
    d=Path(td)
    # Materialize pinned headers, rather than trust any modifications in a working tree.
    names=run(['git','-C',a.upstream,'ls-tree','-r','--name-only',pin,'include']).decode().splitlines()
    for name in names:
        if name.endswith(('.h','.inc')):
            out=d/name; out.parent.mkdir(parents=True,exist_ok=True); out.write_bytes(file_at(name))
    for member,(src,split) in members.items():
        data=file_at('src/hal/'+src)
        if src in ('state_asm.S','int_asm.S'):
            data=re.sub(rb'\bendfunc\b',b'arclet_hal_endfunc',data)
        (d/src).write_bytes(data)
        cmd=[tool('gcc'),'-Os','-ffunction-sections','-fdata-sections','-I'+str(a.idf/'components/xtensa/esp32s3/include'),'-I'+str(a.idf/'components/xtensa/include'),'-I'+str(d/'include')]
        if split:cmd+=['-D__SPLIT__'+split]
        run(cmd+['-c',src,'-o',member+'.o'],cwd=d)
    archive=d/'libxt_hal.a'
    run([tool('ar'),'rcsD',archive,*[m+'.o' for m in members]],cwd=d)
    assert run([tool('ar'),'t',archive]).decode().splitlines()==[m+'.o' for m in members]
    data=archive.read_bytes()
    # Atomic replacement (not a write through a shared cache hard link).
    a.output.parent.mkdir(exist_ok=True,parents=True)
    with tempfile.NamedTemporaryFile(dir=a.output.parent,delete=False) as f:
        f.write(data); name=f.name
    os.chmod(name,0o644); os.replace(name,a.output)
    print(hashlib.sha256(data).hexdigest(),a.output)
