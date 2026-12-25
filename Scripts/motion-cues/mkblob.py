#!/usr/bin/env python3
"""Makes BigSurface/BigSurface/SurfaceMotionCues/MotionCuesBlob.h from blob.c.

    python3 Scripts/motion-cues/mkblob.py

The code is placed inside a page of Apple's CoreMotion, so it must not need anything outside itself.
"""
import re, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE.parent.parent / 'BigSurface/BigSurface/SurfaceMotionCues'
FLAGS = ('-arch x86_64 -mmacosx-version-min=10.12 -Os -fno-stack-protector -fomit-frame-pointer -fno-builtin -mno-avx -ffp-contract=off '
         '-fno-vectorize -fno-slp-vectorize -fno-asynchronous-unwind-tables').split()

with tempfile.TemporaryDirectory() as tmp:
    obj = Path(tmp) / 'blob.o'
    subprocess.check_call(['clang', *FLAGS, '-I', OUT, '-c', HERE / 'blob.c', '-o', obj])
    out = lambda *cmd: subprocess.check_output([*cmd, obj], text=True)
    if re.search(r'^[0-9a-f]{8}', out('otool', '-rv'), re.M) or re.search('literal|const|cstring', out('size', '-m')):
        sys.exit('blob.c needs something outside itself')
    words = [w for line in out('otool', '-X', '-t').splitlines() for w in line.split()[1:]]
    code = b''.join(bytes.fromhex(w) if len(w) == 2 else bytes.fromhex(w)[::-1] for w in words)

rows = ''.join('    ' + ' '.join('0x%02x,' % x for x in code[i:i + 16]) + '\n' for i in range(0, len(code), 16))
(OUT / 'MotionCuesBlob.h').write_text('''//
//  MotionCuesBlob.h
//
//  Machine code of Scripts/motion-cues/blob.c. Made by Scripts/motion-cues/mkblob.py, do not edit.
//
#ifndef MotionCuesBlob_h
#define MotionCuesBlob_h

#include <stdint.h>

static const uint8_t motion_cues_blob[] = {
''' + rows + '''};

#endif /* MotionCuesBlob_h */
''')
print(len(code), 'bytes')
