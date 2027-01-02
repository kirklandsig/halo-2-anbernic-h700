#!/usr/bin/env python3
"""Compiles the game's C++ (upstream's src/*.cpp, written for Microsoft's compiler and 32-bit x86) to ARM objects in out/obj/game.
build.sh runs it and gives it the flags for the processor.

Each unit takes four steps:
  1. clang++ reads it with Microsoft's rules (names, class layout, x86's sizes) and writes optimized LLVM IR;
  2. lower.py replaces what belongs to x86 only: calling conventions, inline assembler, SSE intrinsics;
  3. layout keeps x86's offsets in types with 16-byte vectors;
  4. clang makes ARM code of it. The game packs its data, so ordinary loads and stores are marked as unaligned. Before that the unit
     gets what counts its blocks (COUNT=1), or what such a program has counted (counts.profdata).
Microsoft's names are full of '@', which marks a symbol's version for ELF linkers: it becomes '..at..'.
A unit is compiled again when its text, a header, a flag or one of these tools has changed."""
import functools, hashlib, inspect, os, re, resource, subprocess, sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent)); sys.dont_write_bytecode = True
from lower import lower

here = Path(__file__).resolve().parent; top = here.parent.parent
tree, out = top / 'out/game', top / os.environ.get('OBJ', 'out/obj') / 'game'
JOBS = int(os.environ.get('JOBS', os.cpu_count() or 4))
COUNT, COUNTS = os.environ.get('COUNT') == '1', top / 'counts.profdata'
READ = ('clang++-22 --target=i686-pc-windows-msvc-elf -fms-compatibility-version=13.10 -std=gnu++98 -fms-extensions -fms-compatibility -DPORT_ARM '
        '-Xclang -fdefault-calling-conv=fastcall -Xclang -fno-wchar -fno-exceptions -fno-rtti -fcheck-new -fno-strict-aliasing -fwrapv '
        '-fno-delete-null-pointer-checks -fno-strict-return -fno-finite-loops -fmax-type-align=4 -fno-math-errno -fno-strict-float-cast-overflow '
        '-ffp-contract=off -msse2 -fasm-blocks -w -Wno-error=address-of-temporary -Wno-c++11-narrowing -ferror-limit=3 -include port/compat/msvc.h -Isrc -Iport/compat -Iport/platform -Iinclude '
        '-DGAME_BUILD=1 -O2 -S -emit-llvm').split()
WRITE = ['clang-22', *sys.argv[1:], *'-O2 -Wno-override-module -Xclang -disable-llvm-passes -c -x ir -'.split()]
VECTORS = re.compile(r'<(?:4 x (?:float|i32)|2 x (?:double|i64)|8 x i16|16 x i8)>|\bi128\b')
# Functions that upstream defines as inline in one file and calls from others: these units must bring them along.
INLINE = {}
for row in (here / 'inline.txt').read_text().splitlines():
    if row and not row.startswith('#'): unit, *names = row.split(); INLINE[unit] = set(names)
# Microsoft's "volatile" also orders memory. In the packed animation channels such a field can lie at any address, where ARM's
# ordered loads and stores fault: an ordinary access with a fence does the same.
CHANNELS = ('unknown_1cafc0.cpp', 'unknown_1c62f0.cpp')
# Ten small pictures are in the game's program itself: the icon of a saved game for the Xbox's own menu, and its messages that a disc cannot be
# read. The port shows none of them. They stay out, as all pictures of the game do: their place is there, filled with zeros.
PICTURES = re.compile(r'(?m)^(@[^\n]*?g_(?:saved_game_image|445aa8|445fe8|446a80|446f70|447510|4479b8|447e10|448598)\b[^\n]*? constant \[\d+ x i8\]) c"[^\n]*?"(?=, )')
PICTURED = {'saved_game_storage.cpp': 1, 'unknown_213760.cpp': 8}

# Three units of the port use the game's classes and are read the same way. (Their loads and stores are aligned as usual.)
PORT = {'member_tables.cpp': ('../port/port/link/member_tables.cpp', '-DPORT_LINK_MEMBER_TABLES'), 'start.cpp': ('../port/port/link/start.cpp',),
        'online_offline.cpp': ('../port/port/online/online_offline.cpp',)}

def run(args, text=None):
    p = subprocess.run([str(a) for a in args], input=text, capture_output=True, text=True, cwd=tree)
    if p.returncode: raise RuntimeError(p.stderr[:1500])
    return p.stdout

def ir(unit):
    if unit in PORT: return run([*READ, *PORT[unit][1:], PORT[unit][0], '-o', '-'])
    if unit not in INLINE: return run([*READ, 'src/' + unit, '-o', '-'])
    text = run([*READ, '-femit-all-decls', '-Xclang', '-disable-llvm-passes', 'src/' + unit, '-o', '-'])
    for name in INLINE[unit]:
        text, n = re.subn(r'(^define [^@\n]*)linkonce_odr ([^@\n]*@"' + re.escape(name) + r'"\()', r'\1weak_odr \2', text, flags=re.M)
        if not n: raise RuntimeError(f'{name} is not an inline function here any more (inline.txt)')
    return run(['opt-22', '-S', '-passes=default<O2>', '-o', '-'], text)

def arm(unit):
    s = lower(ir(unit))
    if unit in PICTURED:
        s, n = PICTURES.subn(r'\1 zeroinitializer', s)
        if n != PICTURED[unit]: raise RuntimeError(f'{n} pictures instead of {PICTURED[unit]} (PICTURES)')
    if unit in CHANNELS:
        s = re.sub(r'(?m)^  store atomic volatile ((?:float|i32) [^\n]+?) release, align [0-9]+', r'  fence release\n  store volatile \1, align 1', s)
        s = re.sub(r'(?m)^(  %[^ \n]+ = )load atomic volatile ((?:float|i32), ptr [^ \n]+) acquire, align [0-9]+([^\n]*)$', r'\1load volatile \2, align 1\3\n  fence acquire', s)
    if VECTORS.search(s): s = run([top / 'out/tools/layout'], s)
    s = re.sub(r'(?m)^(?=.*?\b(?:load|store)\b)(?!.*?\batomic\b)(.*?, align )\d+', r'\g<1>1', s)
    # (and what is copied or filled, where a pointer's own promise counts: ptr noundef nonnull align 4 dereferenceable(12) %x)
    s = re.sub(r'\b(ptr (?:(?!byval|inalloca)[a-z_]+(?:\([^()]*\))? )*?)align \d+ ', r'\1', s)
    if unit == CHANNELS[0]: s = re.sub(r'\b(ptr noundef (?:nonnull )?)align \d+ ', r'\g<1>align 1 ', s)
    return s

def counts(s):
    if not COUNT and not COUNTS.is_file(): return s
    passes = ['-passes=pgo-instr-gen,instrprof'] if COUNT else ['-passes=pgo-instr-use', f'-pgo-test-profile-file={COUNTS}', '-no-pgo-warn-mismatch']
    return run(['opt-22', '-S', *passes, '-o', '-'], target() + s).replace(target(), '', 1)

@functools.cache
def target():
    text = subprocess.run([*WRITE[:WRITE.index('-O2')], '-S', '-emit-llvm', '-x', 'c', '-', '-o', '-'], input='int x;', capture_output=True, text=True, check=True).stdout
    return ''.join(l + '\n' for l in text.splitlines() if l.startswith('target '))

def rename(o):
    names = o.with_suffix('.names')
    names.write_text(''.join(f"{n} {n.replace('@', '..at..')}\n" for n in sorted(set(run(['llvm-nm-22', '--format=just-symbols', o]).split())) if '@' in n))
    run(['llvm-objcopy-22', f'--redefine-syms={names}', o]); names.unlink()

def build(job):
    unit, key = job; o = out / (unit + '.o'); k = out / (unit + '.key')
    if o.is_file() and k.is_file() and k.read_text() == key: return unit, False, ''
    try:
        k.unlink(missing_ok=True)
        if unit in PORT: run([a for a in WRITE if a not in ('-Xclang', '-disable-llvm-passes')] + ['-o', o], lower(ir(unit)))
        else: run([*WRITE, '-o', o], counts(arm(unit)))
        rename(o); k.write_text(key); return unit, True, ''
    except (RuntimeError, ValueError) as e: return unit, True, str(e) or 'failed'

def main():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0)); out.mkdir(parents=True, exist_ok=True)
    common = hashlib.sha256(' '.join([*READ, *WRITE]).encode())
    for f in [*sorted((tree / 'include').rglob('*')), *sorted((tree / 'port').rglob('*')), here / 'lower.py', here / 'asm.txt', here / 'layout.cpp']:
        if f.is_file(): common.update(f.read_bytes())
    for f in (ir, arm, rename): common.update(inspect.getsource(f).encode())
    if COUNT or COUNTS.is_file(): common.update(inspect.getsource(counts).encode() + (b'' if COUNT else COUNTS.read_bytes()))
    units = sorted(f.name for f in (tree / 'src').glob('*.cpp')); common = common.hexdigest()
    jobs = [(u, hashlib.sha256((common + ' '.join(sorted(INLINE.get(u, ())))).encode() + (tree / 'src' / u).read_bytes()).hexdigest()) for u in units]
    port = hashlib.sha256((common + str(PORT)).encode())
    for f in sorted((top / 'out/port/port').rglob('*.h')): port.update(f.read_bytes())
    for u, (path, *_) in PORT.items(): key = port.copy(); key.update((tree / path).read_bytes()); jobs.append((u, key.hexdigest()))
    made, failed = 0, []
    with ProcessPoolExecutor(JOBS) as pool:
        for i, (unit, new, error) in enumerate(pool.map(build, jobs, chunksize=4), 1):
            made += new
            if error: failed.append(unit); print(f'{unit}: {error}', flush=True)
            if made and i % 200 == 0: print(f'game: {i} of {len(units)}', flush=True)
    if failed: sys.exit(f'{len(failed)} units of the game failed')
    print(f'game: {len(units)} units, {made} compiled')
    (out / 'units.txt').write_text('\n'.join(str(out / (u + '.o')) for u in units) + '\n')

if __name__ == '__main__': main()
