#!/usr/bin/env python3
"""tree.py <name>...: makes out/<name>, a copy of upstream/<name> with patches/<name>/*.patch applied.
Does nothing when neither the commit nor the patches have changed. Files that come out the same keep their dates."""
import filecmp, hashlib, os, shutil, subprocess, sys
from pathlib import Path
top = Path(__file__).resolve().parent.parent
for name in sys.argv[1:]:
    src, dst, new = top / 'upstream' / name, top / 'out' / name, top / 'out' / (name + '.new')
    patches = sorted((top / 'patches' / name).glob('*.patch'))
    stamp = hashlib.sha256(b''.join([(src / 'COMMIT').read_bytes()] + [p.name.encode() + p.read_bytes() for p in patches])).hexdigest()
    mark = top / 'out' / (name + '.stamp')
    if dst.is_dir() and mark.is_file() and mark.read_text() == stamp: continue
    shutil.rmtree(new, ignore_errors=True); shutil.copytree(src, new)
    for p in patches:
        r = subprocess.run(['patch', '-p1', '-s', '--no-backup-if-mismatch', '-F0', '-i', str(p)], cwd=new, capture_output=True, text=True)
        if r.returncode: sys.exit(f'{p}: does not apply\n{r.stdout}{r.stderr}')
    if dst.is_dir():
        for f in new.rglob('*'):
            old = dst / f.relative_to(new)
            if f.is_file() and old.is_file() and filecmp.cmp(f, old, shallow=False): os.utime(f, ns=(old.stat().st_atime_ns, old.stat().st_mtime_ns))
        shutil.rmtree(dst)
    new.rename(dst); mark.write_text(stamp); print(f'out/{name}: {len(patches)} patches')
