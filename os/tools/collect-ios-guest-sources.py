#!/usr/bin/env python3
"""Stage attributable specimen receipts and original notices; does not grant release clearance."""
from argparse import ArgumentParser
import hashlib,json,re
from pathlib import Path
import subprocess as sp
p=ArgumentParser()
for n in ('project','packages','build','upstream','output'):p.add_argument('--'+n,type=Path,required=True)
a=p.parse_args(); project=a.project.resolve(); fw=a.packages/'framework-espidf'; gcc=a.packages/'toolchain-xtensa-esp-elf'
out=a.output.resolve(); out.mkdir(parents=True,exist_ok=True)
sha=lambda data:hashlib.sha256(data).hexdigest()
raw=(a.build/'firmware.bin').read_bytes(); factory=(a.build/'firmware.factory.bin').read_bytes()
assert factory[0x10000:0x10000+len(raw)]==raw
stored={}
def put(key,data):
    to=out/key; to.parent.mkdir(exist_ok=True,parents=True); to.write_bytes(data); stored[key]=sha(data)
def cp(key,path):put(key,path.read_bytes())
def git(repo,*args):return sp.check_output(['git','-C',str(repo),*args])
up='b014610edd0096a0fbba4adbbbe124aa0d4a9158'
put('notices/xtensa-hal/LICENSE',git(a.upstream,'show',up+':LICENSE'))
for base,who,names in [
(fw,'esp-idf',['LICENSE','components/esp_phy/lib/LICENSE','components/esp_coex/lib/LICENSE','components/bt/controller/lib_esp32c3_family/LICENSE','components/bt/controller/lib_esp32c3_family/README.md','components/bt/host/nimble/nimble/LICENSE','components/lwip/lwip/COPYING','components/mbedtls/mbedtls/LICENSE','components/bootloader/subproject/components/micro-ecc/micro-ecc/LICENSE.txt','components/heap/tlsf/include/tlsf.h']),
(gcc,'c-and-cxx-runtimes',['share/licenses/gcc/COPYING3','share/licenses/gcc/COPYING.RUNTIME','share/licenses/picolibc/COPYING.picolibc','share/licenses/picolibc/COPYING.NEWLIB','share/licenses/picolibc/COPYING.GPL2']),
(project,'arclet',['LICENSE','build/toolchain/sdk/LICENSE','build/toolchain/studio/LICENSE','toolchain.lock.json'])]:
    for k in names: cp('notices/'+who+'/'+k,base/k)
little=project/'managed_components/joltwallet__littlefs'
rows=json.loads((little/'CHECKSUMS.json').read_bytes())['files']
for rec in rows:
    file=(little/rec['path']).resolve(); assert file.is_relative_to(little.resolve()); data=file.read_bytes()
    if sha(data)!=rec['hash'] or len(data)!=rec['size']: raise ValueError(f'LittleFS component file mismatch: {rec["path"]}')
for k in ['LICENSE','src/littlefs/LICENSE.md','idf_component.yml','CHECKSUMS.json','.component_hash']:
    cp('notices/littlefs/'+k,little/k)
for k in ['windowspill_asm.S','int_asm.S','state_asm.S','interrupts.c']:
    put('source/xtensa-hal/src/hal/'+k,git(a.upstream,'show',up+':src/hal/'+k))
for k in git(a.upstream,'ls-tree','-r','--name-only',up,'include').decode().splitlines():
    if k.endswith(('.h','.inc')):put('source/xtensa-hal/'+k,git(a.upstream,'show',up+':'+k))
mods={}
for module in ['games','friends','chat','players','settings','arclet-id','os-selftest']:
    gdir='os/selftest' if module=='os-selftest' else 'apps/'+module
    meta=json.loads((project/gdir/'game.json').read_bytes())
    payload=(project/'build/games'/(module+'.esp32s3.arc')).read_bytes()
    if meta['license']!='GPL-3.0-or-later' or raw.count(payload)!=1:raise ValueError('missing or duplicate '+module)
    mods[module]={'source':gdir,'manifest_license':meta['license'],'sha256':sha(payload)}
    for fn in git(project,'ls-tree','-r','--name-only','HEAD',gdir).decode().splitlines():
        # System module folders only, no unrelated game assets.
        put('source/product/'+fn,git(project,'show','HEAD:'+fn))
status={'target':'studio-s3','scope':'same-build evidence; final release still requires signed official manifest, matching host binary inventory, reviewed terms and approved delivery','source':git(project,'rev-parse','HEAD').decode().strip(),'factory_sha256':sha(factory),'firmware_sha256':sha(raw),'hal_upstream':up,'component_files_checked':len(rows),'system_modules':mods,'source_and_notice_files':stored}
(out/'source-notice-manifest.json').write_text(json.dumps(status,sort_keys=True,indent=2)+'\n')
print(f"{len(mods)} exact embedded modules; {len(rows)} LittleFS component files; {len(stored)} source/notice records")
