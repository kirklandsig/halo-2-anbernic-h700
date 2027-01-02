#!/usr/bin/env python3
"""Compares two 32-bit ARM object files (or programs' parts) function by function.

    compare.py ours.o theirs.o [--names] [--show FUNCTION]

Two functions are the same when their instruction bytes are the same after the fields a relocation fills in are blanked,
and every relocation has the same place, type and target. A target is a global name, or for anything local (strings,
tables, static variables) its content, so that a different order of the strings in a file does not count.
Data (.data, .rodata, .bss) that has a name is compared in the same way."""
import argparse, collections, hashlib, re, struct, subprocess, sys

SHF_WRITE, SHF_ALLOC, SHF_EXEC, SHF_MERGE, SHF_STRINGS = 1, 2, 4, 16, 32
R = {2: 'ABS32', 3: 'REL32', 10: 'THM_CALL', 28: 'CALL', 29: 'JUMP24', 30: 'THM_JUMP24', 38: 'TARGET1', 40: 'V4BX', 42: 'PREL31',
     43: 'MOVW', 44: 'MOVT', 45: 'MOVW_PREL', 46: 'MOVT_PREL', 47: 'THM_MOVW', 48: 'THM_MOVT', 102: 'THM_JUMP11', 104: 'TLS_GD32',
     105: 'TLS_LDM32', 107: 'TLS_IE32', 108: 'TLS_LE32', 24: 'GOTOFF32', 25: 'BASE_PREL', 26: 'GOT_BREL', 96: 'GOT_PREL'}

def clean(name): return re.sub(r'\?A0x[0-9A-F]{8}@', '?A0x*@', name.replace('..at..', '@'))      # (the number of an unnamed namespace is made from the source's path)

class Object:
    def __init__(self, path):
        d = self.d = open(path, 'rb').read(); self.path = path
        assert d[:6] == b'\x7fELF\x01\x01', path + ': not a 32-bit little-endian ELF file'
        shoff, = struct.unpack_from('<I', d, 32); entry, n, strs = struct.unpack_from('<HHH', d, 46)
        first = struct.unpack_from('<10I', d, shoff)
        n = n or first[5]; strs = first[6] if strs == 0xffff else strs
        self.sh = [struct.unpack_from('<10I', d, shoff + entry * i) for i in range(n)]
        table = self.raw(strs)
        self.names = [table[s[0]:table.index(0, s[0])].decode() for s in self.sh]
        self.syms, self.rel, ext = [], collections.defaultdict(list), None
        for i, s in enumerate(self.sh):
            if s[1] == 18: ext = self.raw(i)
        for i, s in enumerate(self.sh):
            if s[1] == 2:
                strings = self.raw(s[6])
                for k, (name, value, size, info, other, sec) in enumerate(struct.iter_unpack('<IIIBBH', self.raw(i))):
                    if sec == 0xffff: sec = struct.unpack_from('<I', ext, 4 * k)[0]
                    elif sec >= 0xff00: sec = -sec
                    text = strings[name:strings.index(0, name)].decode()
                    self.syms.append((clean(text), value, size, info & 15, info >> 4, sec))
        for i, s in enumerate(self.sh):
            if s[1] == 9:
                for off, info in struct.iter_unpack('<II', self.raw(i)): self.rel[s[7]].append((off, info & 255, info >> 8))
        for v in self.rel.values(): v.sort()
        self.at = collections.defaultdict(list)          # section -> named things in it
        for name, value, size, kind, bind, sec in self.syms:
            if sec > 0 and kind in (0, 1, 2, 6) and name and not name.startswith('$'): self.at[sec].append((value & ~1 if kind == 2 else value, size, name, kind, bind))
        self.memo = {}

    def raw(self, i):
        s = self.sh[i]
        return b'' if s[1] == 8 else self.d[s[4]:s[4] + s[5]]

    def addend(self, body, off, kind):
        w, = struct.unpack_from('<I', body, off)
        if kind in (2, 3, 24, 25, 26, 38, 96, 104, 105, 107, 108): return w - (1 << 32 if w >> 31 else 0), 0
        if kind == 42: v = w & 0x7fffffff; return v - (1 << 31 if v >> 30 else 0), w & 0x80000000
        if kind in (43, 44, 45, 46): v = (w >> 4 & 0xf000) | (w & 0xfff); return v - (1 << 16 if v >> 15 else 0), w & ~0xf0fff
        if kind in (28, 29): v = w & 0xffffff; return (v - (1 << 24 if v >> 23 else 0)) * 4, w & 0xff000000
        a, b = w & 0xffff, w >> 16
        if kind in (47, 48):
            v = (a & 15) << 12 | (a >> 10 & 1) << 11 | (b >> 12 & 7) << 8 | (b & 255)
            return v - (1 << 16 if v >> 15 else 0), (a & ~0x40f) | (b & ~0x70ff) << 16
        if kind in (10, 30):
            s, j1, j2 = a >> 10 & 1, b >> 13 & 1, b >> 11 & 1
            v = s << 24 | (1 ^ j1 ^ s) << 23 | (1 ^ j2 ^ s) << 22 | (a & 0x3ff) << 12 | (b & 0x7ff) << 1
            return v - (1 << 25 if s else 0), (a & ~0x7ff) | (b & ~0x2fff) << 16
        if kind == 40: return 0, w
        raise SystemExit(f'{self.path}: relocation type {kind} is not known to this tool')

    def target(self, sym, add, kind):
        """What a relocation means, in words that do not depend on the file's own order or numbering."""
        name, value, size, skind, bind, sec = self.syms[sym]
        if kind in (28, 29): add += 8
        elif kind in (10, 30): add += 4
        if bind != 0 or sec <= 0: return (name, add)
        where = value + add if not (skind == 2) else (value & ~1) + add
        flags = self.sh[sec][2]
        if flags & SHF_STRINGS:
            body = self.raw(sec); start = max(0, min(where, len(body)))
            return ('string', body[start:body.index(0, start)] if 0 in body[start:] else body[start:])
        best = None
        for v, sz, nm, k, b in self.at[sec]:
            if v <= where < v + max(sz, 1) and (best is None or (b, sz) > (best[4], best[1])): best = (v, sz, nm, k, b)
        if best and best[4]: return (best[2], where - best[0])
        kindname = 'bss' if self.sh[sec][1] == 8 else 'text' if flags & SHF_EXEC else 'data' if flags & SHF_WRITE else 'const'
        if best:
            nm = re.sub(r'\d+', '#', best[2]) if best[2].startswith('.L') else best[2]
            return (kindname, nm, best[1], self.digest(sec, best[0], best[1]) if kindname == 'const' else '', where - best[0])
        if flags & SHF_MERGE: w = self.sh[sec][9] or 4; return (kindname, self.raw(sec)[where:where + w].hex())
        base = re.sub(r'\.L[\w.]*', '.L', self.names[sec])
        return (kindname, base, self.sh[sec][5], self.digest(sec, 0, self.sh[sec][5]) if kindname == 'const' else '', where)

    def part(self, sec, start, size):
        """Bytes with the relocated fields blanked, and the relocations."""
        s = self.sh[sec]
        if s[1] == 8: return b'', []
        body = bytearray(self.raw(sec)); out = []
        for off, kind, sym in self.rel.get(sec, ()):
            if not start <= off < start + size: continue
            add, rest = self.addend(body, off, kind)
            struct.pack_into('<I', body, off, rest & 0xffffffff)
            t = self.target(sym, add, kind)
            if kind != 40: out.append((off - start, R.get(kind, kind), t))
        return bytes(body[start:start + size]), out

    def digest(self, sec, start, size):
        key = (sec, start, size)
        if key not in self.memo:
            self.memo[key] = 'loop'
            body, rel = self.part(sec, start, size)
            self.memo[key] = hashlib.sha1(body + repr(rel).encode()).hexdigest()[:12]
        return self.memo[key]

    def parts(self):
        """name -> (kind, size, bytes, relocations) of every function and every named piece of data."""
        out = {}
        for name, value, size, kind, bind, sec in self.syms:
            if sec <= 0 or not self.sh[sec][2] & SHF_ALLOC or kind not in (1, 2, 6) or name.startswith('.L'): continue
            f = kind == 2; value = value & ~1 if f else value
            body, rel = self.part(sec, value, size)
            what = 'function' if f else 'bss' if self.sh[sec][1] == 8 else 'data' if self.sh[sec][2] & SHF_WRITE else 'const'
            key = name if bind else name + ' (local)'
            while key in out and out[key] != (what, size, body, rel): key += "'"
            out[key] = (what, size, body, rel)
        return out

def compare(a, b, names=False):
    x, y = Object(a).parts(), Object(b).parts()
    result = collections.defaultdict(list)
    for n in sorted(set(x) | set(y)):
        if n not in y: result['only in the first'].append((n, x[n][0], x[n][1])); continue
        if n not in x: result['only in the second'].append((n, y[n][0], y[n][1])); continue
        p, q = x[n], y[n]
        if p == q: result['same'].append((n, p[0], p[1]))
        elif p[2] == q[2] and p[1] == q[1]: result['other targets'].append((n, p[0], p[1], [(i, j) for i, j in zip(p[3], q[3]) if i != j][:3]))
        else: result['different'].append((n, p[0], p[1], q[1]))
    count = lambda k, w: sum(1 for r in result[k] if r[1] == w)
    f = {k: count(k, 'function') for k in ('same', 'different', 'other targets', 'only in the first', 'only in the second')}
    g = {k: len(result[k]) - f[k] for k in f}
    print(f"functions: {f['same']} same, {f['different']} different, {f['other targets']} with other targets, {f['only in the first']} / {f['only in the second']} only in one; "
          f"data: {g['same']} same, {g['different']} different, {g['other targets']} with other targets, {g['only in the first']} / {g['only in the second']} only in one")
    for k in ('different', 'other targets', 'only in the first', 'only in the second'):
        for r in result[k][:None if names else 12]: print(f'  {k}:', *r)
        if not names and len(result[k]) > 12: print(f'  ... {len(result[k]) - 12} more {k}')
    return result

if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('first'); p.add_argument('second'); p.add_argument('--names', action='store_true'); p.add_argument('--show')
    o = p.parse_args()
    if o.show:
        for f in (o.first, o.second):
            v = Object(f).parts().get(o.show); print(f, v and (v[0], v[1])); [print('   ', r) for r in (v[3] if v else ())]
        sys.exit()
    r = compare(o.first, o.second, o.names)
    sys.stdout.flush(); sys.exit(any(r[k] for k in r if k != 'same'))
