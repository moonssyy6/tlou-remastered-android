#!/usr/bin/env python3
"""Read-only PS4 dump inventory for TLOU II bring-up. No game content is exported."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import sys

GIB=1024**3
LANGS={"brazilian","pt-br","pt_br","portuguese","english","french","german","italian","spanish","japanese","russian","polish","turkish","arabic"}
KEEP={"brazilian","pt-br","pt_br","portuguese"}
MAX_SFO=1024*1024

def read_sfo(path):
    if path.stat().st_size > MAX_SFO:
        raise ValueError("PARAM.SFO too large")
    data=path.read_bytes()
    if len(data)<20 or data[:4]!=b"\x00PSF":
        raise ValueError("invalid PARAM.SFO")
    _, keyoff, valoff, count=struct.unpack_from("<4I",data,4)
    if not (20+16*count<=keyoff<=valoff<=len(data)):
        raise ValueError("invalid PARAM.SFO offsets")
    result={}
    for i in range(count):
        k,fmt,n,cap,v=struct.unpack_from("<HHIII",data,20+16*i)
        p=keyoff+k
        if p>=valoff or n>cap or valoff+v+cap>len(data):
            raise ValueError("invalid PARAM.SFO entry")
        end=data.find(b"\0",p,valoff)
        if end<0:
            raise ValueError("invalid PARAM.SFO key")
        key=data[p:end].decode("ascii")
        if key in result: raise ValueError("duplicate PARAM.SFO key")
        raw=data[valoff+v:valoff+v+n]
        if fmt in (0x0204,0x0004):
            result[key]=raw.rstrip(b"\0").decode("utf-8",errors="replace")
        elif fmt==0x0404 and n==4:
            result[key]=struct.unpack("<I",raw)[0]
    return result

def sha(path):
    h=hashlib.sha256()
    with path.open("rb") as f:
        for b in iter(lambda:f.read(1024*1024),b""):
            h.update(b)
    return h.hexdigest()

def language(name):
    words=set(re.findall(r"[a-z]+(?:[-_]br)?",name.lower()))
    found=words&LANGS
    return next(iter(found)) if len(found)==1 else None

def inspect(root, reserve_gib=10):
    root=Path(root).resolve(strict=True)
    if not root.is_dir(): raise ValueError("select an extracted game directory")
    sfo=root/"sce_sys"/"param.sfo"
    exe=root/"eboot.bin"
    if sfo.is_symlink() or exe.is_symlink() or (root/"sce_sys").is_symlink():
        raise ValueError("symbolic link in required metadata")
    info=read_sfo(sfo)
    title=str(info.get("TITLE",""))
    serial=str(info.get("TITLE_ID",""))
    if not re.fullmatch(r"CUSA\d{5}",serial) or not re.search(r"last of us.*(?:part|parte)\s*(?:ii|2)\b",title,re.I):
        raise ValueError("metadata does not identify TLOU Part II PS4")
    if not exe.is_file(): raise ValueError("missing eboot.bin")
    with exe.open("rb") as f: magic=f.read(4).hex()
    files=[]; candidates=[]; total=0
    for folder,dirs,names in os.walk(root,followlinks=False):
        dirs[:]=sorted(d for d in dirs if not (Path(folder)/d).is_symlink())
        for name in sorted(names):
            p=Path(folder)/name
            if p.is_symlink() or not p.is_file(): continue
            rel=p.relative_to(root).as_posix()
            n=p.stat().st_size; total+=n
            files.append({"path":rel,"bytes":n})
            lang=language(name)
            if lang and lang not in KEEP and p.suffix.lower() in {".psarc",".pak",".bnk",".pck",".wem"}:
                candidates.append({"path":rel,"bytes":n,"language_hint":lang,"verified_optional":False})
    free=shutil.disk_usage(root).free
    return {"format":1,"title":title,"serial":serial,"version":info.get("APP_VER"),"eboot_sha256":sha(exe),"eboot_magic":magic,"bytes":total,"free_bytes":free,"reserve_bytes":int(reserve_gib*GIB),"language_candidates":candidates,"candidate_bytes":sum(x["bytes"] for x in candidates),"safe_to_delete":[],"files":files,"playability":"unverified","note":"Candidates are names only, not verified optional. Do not delete. No game data or executable bytes are exported."}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("root",type=Path)
    p.add_argument("--reserve-gib",type=float,default=10)
    a=p.parse_args()
    if not 0<=a.reserve_gib<=100: p.error("reserve must be 0..100 GiB")
    try: print(json.dumps(inspect(a.root,a.reserve_gib),ensure_ascii=False,indent=2))
    except (OSError,ValueError,struct.error) as e:
        print("ERROR: "+str(e),file=sys.stderr); return 1
    return 0

if __name__=="__main__": sys.exit(main())
