#!/bin/sh
# Builds the one-file installer: stub (tools/instalador.cpp) + zip {herramientas, fuente, LEEME, Mejorar_videos} + trailer.
# usage: tools/pack_installer.sh <herramientas_dir> <out.exe>      (run from the repo root; needs clang++ and python)
set -e
HT="$1"; OUTEXE="$2"; [ -d "$HT" ] && [ -n "$OUTEXE" ] || { echo "usage: $0 <herramientas_dir> <out.exe>"; exit 1; }
TMP=$(mktemp -d); R="$TMP/TvC Stars"; mkdir -p "$R"
sh tools/pack_src.sh "$R/fuente" >/dev/null
cp paquete/LEEME.txt paquete/Mejorar_videos.bat "$R/"
windres res/tvc.rc -O coff -o "$TMP/icon.o"
clang++ -std=c++17 -O2 -municode -mwindows tools/instalador.cpp "$TMP/icon.o" -o "$TMP/stub.exe" -lgdiplus -lole32 -lshell32 -lwinhttp -ldwmapi -luuid -lshcore -static
python - "$TMP" "$HT" "$OUTEXE" <<'PY'
import os,sys,zipfile,struct,shutil
tmp,ht,out=sys.argv[1:4];root=os.path.join(tmp,'TvC Stars');n=0
z=os.path.join(tmp,'p.zip')
with zipfile.ZipFile(z,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as f:
    for base,arc in((root,'TvC Stars'),(ht,'TvC Stars/herramientas')):
        for d,_,fs in os.walk(base):
            for x in fs:
                p=os.path.join(d,x);f.write(p,arc+'/'+os.path.relpath(p,base).replace(os.sep,'/'));n+=1
with open(out,'wb') as o:
    o.write(open(os.path.join(tmp,'stub.exe'),'rb').read());off=o.tell()
    with open(z,'rb') as i: shutil.copyfileobj(i,o,1<<20)
    o.write(struct.pack('<QII',off,n,0x53435654))
print(out,os.path.getsize(out)//1048576,'MB,',n,'files')
PY
rm -rf "$TMP"
