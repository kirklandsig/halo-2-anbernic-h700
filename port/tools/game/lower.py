"""Turns LLVM IR made for 32-bit x86 into IR that means the same on ARM.

Three things are replaced: x86's calling conventions (every function of the game and every call of it is in this build, so
all of them can use ARM's; see THROUGH, too), the few x86 intrinsics, and the inline assembler. Shifts get x86's limit (shifts()). The assembler
is recognized by its text; a text that is not known stops the build. The short ones (rounding, bit scan, time stamp, 1/x, 1/sqrt(x)) become calls of
functions in src/game/native.c, the long ones (asm.txt) calls of functions in src/game/vectors.c and geometry.c."""
import re
from pathlib import Path

functions = {'h2_time': 'i64 ()', 'h2_nearest': 'i32 (float)', 'h2_trunc': 'i32 (float)', 'h2_bsf': 'i32 (i32)', 'h2_bsr': 'i32 (i32)',
             'h2_rcp': 'float (float)', 'h2_rsqrt': 'float (float)', 'h2_product': 'i32 (float, float)', 'h2_clear_flags': 'void ()',
             'h2_mask_faults': 'void ()', 'llvm.debugtrap': 'void ()'}
known = {}                      # text -> (function, result, pointers)
for row in Path(__file__).with_name('asm.txt').read_text().splitlines():
    if row and not row.startswith('#'):
        name, result, n, text = row.split(' ', 3)
        known[text] = name, result, int(n)
        functions[name] = f"{result} ({', '.join(['ptr'] * int(n))})"

STATEMENT = re.compile(r'  (?:(%\d+) = )?(?:tail )?call (void|i32|i64) asm sideeffect inteldialect "([^"]*)", "[^"]*"\((.*)\) #\d+(?:, !noalias !\d+)?, !srcloc !\d+')
# the game's two changes of the SSE control word: forget the flags raised so far, and let no operation fault
CONTROL = (r'^  call void @llvm\.x86\.sse\.stmxcsr\(ptr nonnull (%\d+)\)\n'
           r'  (%\d+) = load i32, ptr \1, align 4\n'
           r'  (%\d+) = (and|or) i32 \2, (-64|8064)\n'
           r'  store i32 \3, ptr (%\d+), align 4\n'
           r'  call void @llvm\.x86\.sse\.ldmxcsr\(ptr nonnull \6\)')

# Who calls a virtual function through a pointer calls a helper that the compiler writes. It takes the function from the object's table and goes
# on to it, whatever the arguments are: "...". On x86 these are on the stack. On ARM three of them are in registers, and LLVM does not know that
# they have to last: it used r1 for the address, and the list of results after a match took that for the player. So they are named here.
THROUGH = re.compile(r'(?m)^(define [^\n]*@"\?\?_9[^"\n]*"\(ptr noundef %0), \.\.\.(\)[^\n]*\n(?:  %[^\n]*\n)*  musttail call (?:x86_thiscallcc )?[^\n(]*)\(ptr, \.\.\.\) (%\d+\(ptr noundef %0), \.\.\.\)')

def control(m):
    name = {('and', '-64'): 'h2_clear_flags', ('or', '8064'): 'h2_mask_faults'}.get((m[4], m[5]))
    # (the two casts keep LLVM's numbering of unnamed values)
    return f'  call void @{name}()\n  {m[2]} = ptrtoint ptr {m[1]} to i32\n  {m[3]} = ptrtoint ptr {m[6]} to i32' if name else m[0]

def long_text(m, lines, i, done):
    """One of asm.txt's texts: a call with the addresses the assembler was given."""
    dest, kind, body, params = m.groups()
    name, result, n = known[body]
    values = re.findall(r'elementtype\([^)]+\) (%\d+|@"[^"]+"|@[\w.]+)', params)
    if name == 'h2_compose':                    # a naked function: its arguments are the function's own
        sig = done[-1]
        if not ('x86_fastcallcc i32 ' in sig and '(ptr inreg noundef %0, ptr inreg noundef %1, ptr noundef %2)' in sig and not values and lines[i + 1] == '  unreachable'):
            raise ValueError('compose signature')
        attr = sig.split()[-2]
        for j in range(i + 1, len(lines)):
            if lines[j].startswith('attributes ' + attr + ' = { naked '): lines[j] = lines[j].replace('{ naked ', '{ '); break
        else: raise ValueError('compose attributes')
        values = ['%0', '%1', '%2']; lines[i + 1] = '  ret i32 ' + dest
    if name == 'h2_color4':
        if values[:4] != values[7:]: raise ValueError('color alias')
        values = values[:7]
    if name == 'h2_fold':
        if len(values) != 11 or values[:8] != [values[-1]] * 8: raise ValueError('fold alias')
        values = values[-3:]
    if name in ('h2_rgb', 'h2_argb'):
        start = 9 if name == 'h2_rgb' else 11
        if len(values) != 2 * start - 4 or set(values[:start] + values[start + n - 1:]) != {values[0]}: raise ValueError('color slot')
        values = [values[0]] + values[start:start + n - 1]
    if result != kind or len(values) != n: raise ValueError('vector signature')
    return (dest + ' = ' if dest else '') + 'call ' + result + ' @' + name + '(' + ', '.join('ptr ' + v for v in values) + ')'

SHIFT = re.compile(r'  (?P<to>%[^ ]+) = (?P<op>shl|lshr|ashr) (?:(?:nuw|nsw|exact) )*(?P<type>i32|<\d+ x i32>) (?P<value>.+), (?P<count>%[^ ,]+)')
VALUE = re.compile(r'  (%[^ ]+) = (.*)')

def shifts(code):
    """x86 takes the lowest five bits of a shift's count, ARM the lowest eight. The game's C++ was written after the Xbox's machine code, so it may
    rely on that. Where a count is not plainly in range, it is limited here. (Shifts of 8 and 16 bits are not the source's, whose C makes 32 of
    them: LLVM writes them where it knows the range. 64 bits are shifted by a helper on x86, with zero as the result of 64 and more, as on ARM.)"""
    done, values, n = [], {}, 0
    def below(v, limit, depth=0):
        t = values.get(v, '') if depth < 8 else ''
        if m := re.fullmatch(r'and (?:i\d+ [^ ]+, (\d+)|<\d+ x i32> [^ ]+, splat \(i32 (\d+)\))', t): return int(m[1] or m[2]) < limit
        if m := re.fullmatch(r'zext (?:nneg )?i(\d+) ([^ ]+) to i\d+', t): return 2 ** int(m[1]) <= limit or below(m[2], limit, depth + 1)
        if m := re.fullmatch(r'trunc (?:nuw |nsw )*i\d+ ([^ ]+) to i\d+', t): return below(m[1], limit, depth + 1)
        if m := re.fullmatch(r'sub (?:nuw |nsw )*i\d+ (\d+), ([^ ]+)', t): return int(m[1]) < limit and below(m[2], int(m[1]) + 1, depth + 1)
        if m := re.fullmatch(r'xor i\d+ ([^ ]+), (\d+)', t): return int(m[2]) < limit and limit & limit - 1 == 0 and below(m[1], limit, depth + 1)
        return False
    for line in code.splitlines():
        if line.startswith('define '): values = {}
        m = SHIFT.fullmatch(line)
        if m and not below(m['count'], 32):
            n += 1; done.append(f"  %x86.{n} = and {m['type']} {m['count']}, {31 if m['type'] == 'i32' else 'splat (i32 31)'}")
            line = f"  {m['to']} = {m['op']} {m['type']} {m['value']}, %x86.{n}"
        elif m := VALUE.fullmatch(line): values[m[1]] = m[2]
        done.append(line)
    if left := [l for l in done if re.search(r' = (?:shl|lshr|ashr) (?:(?:nuw|nsw|exact) )*(?:i32|<\d+ x i32>) ', l) and not SHIFT.fullmatch(l) and not re.search(r', (?:\d+|splat \(i32 \d+\)|<(?:i32 (?:\d+|poison)(?:, )?)+>)$', l)]:
        raise ValueError('a shift in a form that is not known: ' + left[0])
    return '\n'.join(done) + '\n'

def lower(code):
    # a block of arguments passed by value is already laid out in memory: pass its address
    code = code.replace('alloca inalloca ', 'alloca ')
    code = re.sub(r'\binalloca\(<\{[^()\n]*\}>\) ?', '', code)
    code = code.replace('@llvm.x86.sse.rsqrt.ss', '@h2_rsqrtss')
    code = re.sub(r'^declare void @llvm\.x86\.sse\.[ls][dt]mxcsr.*\n', '', code, flags=re.M)
    code = re.sub(CONTROL, control, code, flags=re.M)
    rest = ''.join(f', i32 %r{n}' for n in (1, 2, 3)); code = THROUGH.sub(rf'\g<1>{rest}\2\3{rest})', code)
    if re.search(r'musttail [^\n]*\.\.\.', code): raise ValueError('a helper passes arguments on that are not named')
    done, lines, pending = [], code.splitlines(), None        # pending: a value left on the x87 stack or in a register for the next statement
    for i, line in enumerate(lines):
        if ' asm ' not in line:
            if pending is not None: raise ValueError('assembler in several statements')
            done.append(line); continue
        m = STATEMENT.fullmatch(line)
        if not m: raise ValueError('asm syntax')
        dest, kind, body, params = m.groups()
        ins = body.split(r'\0A\09')
        args = re.findall(r'elementtype\((?:i32|i64|float)\) (%\d+|@"[^"]+")', params)
        tmp = f'%a53.{i}.'
        def put(s): done.append('  ' + s)
        def rd(t, p, n='in'): v = tmp + n; put(f'{v} = load {t}, ptr {p}, align 1'); return v
        def store(t, v, p): put(f'store {t} {v}, ptr {p}, align 1')
        def call(d, t, n, v): put(f'{d} = call {t} @{n}({v})')
        if pending:
            op, v = pending; pending = None
            if op == 'fld' and ins == ['fld dword ptr $1']:
                put(f'{dest} = load float, ptr {args[0]}, align 1'); pending = ('pair', (v, dest))
            elif op == 'pair' and body == 'fmulp st(1), st(0)':
                call(dest, 'i32', 'h2_product', f'float {v[0]}, float {v[1]}'); pending = ('product', dest)
            elif op == 'product' and body == 'fistp dword ptr $0':
                put(f'{dest} = or i32 {v}, 0'); store('i32', dest, args[0]); pending = ('high', (dest, args[0]))
            elif op == 'high' and body == 'shl dword ptr $0, $$24' and v[1] == args[0]:
                put(f'{dest} = shl i32 {v[0]}, 24'); store('i32', dest, args[0])
            elif op == 'fld' and ins == ['fistp dword ptr $0']:
                d = dest or tmp + 'int'; call(d, 'i32', 'h2_nearest', 'float ' + v); store('i32', d, args[0])
            elif (op, body) in [('bsr', 'mov $0, eax'), ('bsf', 'mov $0, ecx'), ('time', 'mov $0, eax')]:
                if dest: put(f'{dest} = or i32 {v}, 0')
                store('i32', v, args[0])
            else: raise ValueError('unpaired')
        elif body == 'wbinvd' and kind == 'void' and not params: put('fence seq_cst')
        elif body in known: put(long_text(m, lines, i, done))
        elif ins in (['fld dword ptr $2', 'fistp dword ptr $0'], ['fld dword ptr $1', 'fistp dword ptr $0']):
            v = rd('float', args[1]); d = dest or tmp + 'int'
            call(d, 'i32', 'h2_nearest', 'float ' + v); store('i32', d, args[0])
        elif ins in (['fld dword ptr $1'], ['fld dword ptr $0']):
            v = dest or tmp + 'f'; put(f'{v} = load float, ptr {args[0]}, align 1'); pending = ('fld', v)
        elif ins[:2] == ['movss xmm0, $1', 'cvttss2si eax, xmm0'] and ins[2:] in ([], ['and eax, $$65535']):
            v = rd('float', args[0]); d = dest if len(ins) == 2 else tmp + 'n'
            call(d, 'i32', 'h2_trunc', 'float ' + v)
            if dest != d: put(f'{dest} = and i32 {d}, 65535')
        elif ins == ['rdtsc'] or ins == ['rdtsc', 'mov $0, eax']:
            v = dest or tmp + 'count'; call(v, 'i64', 'h2_time', '')
            if not dest:
                lo = tmp + 'lo'; put(f'{lo} = trunc i64 {v} to i32')
                if args: store('i32', lo, args[0])
                else: pending = ('time', lo)
        elif ins == ['push ebx', 'pop ebx', 'rdtsc', 'mov dword ptr $0, eax', 'mov dword ptr $1[$$4], edx'] and args[0] == args[1]:
            call(dest, 'i64', 'h2_time', ''); store('i64', dest, args[0])
        elif ins == ['int $$3']: put('call void @llvm.debugtrap()')
        elif ins in (['rsqrtss xmm0, $2', 'movss $0, xmm0'], ['rcpss xmm0, $1', 'movss $0, xmm0']):
            v = rd('float', args[1]); d = tmp + 'fp'
            call(d, 'float', 'h2_rsqrt' if ins[0].startswith('rsqrt') else 'h2_rcp', 'float ' + v)
            if dest: put(f'{dest} = bitcast float {d} to i32')
            store('float', d, args[0])
        elif ins in (['bsf ecx, $0'], ['bsr eax, $1']):
            d = dest or tmp + 'scan'; call(d, 'i32', 'h2_' + body[:3], 'i32 ' + rd('i32', args[0])); pending = (body[:3], d)
        elif ins in (['bsf ecx, $1', 'mov $0, ecx'], ['mov ecx, $$-1', 'bsf ecx, $2', 'mov $0, ecx']):
            d = dest or tmp + 'scan'; call(d, 'i32', 'h2_bsf', 'i32 ' + rd('i32', args[1])); store('i32', d, args[0])
        elif len(ins) == 5 and ins[:2] in (['fld dword ptr $2', 'fld dword ptr $3'], ['fld dword ptr $3', 'fld dword ptr $4']) and \
                ins[2] in ('fmulp st(1), st(0)', 'fmulp st(1), st') and ins[3:] == ['fistp dword ptr $0', 'shl dword ptr $1, $$24'] and args[0] == args[1]:
            a, b = rd('float', args[2], 'a'), rd('float', args[3], 'b')
            call(tmp + 'p', 'i32', 'h2_product', f'float {a}, float {b}')
            d = dest or tmp + 'sh'; put(f'{d} = shl i32 {tmp}p, 24'); store('i32', d, args[0])
        else: raise ValueError('assembler not known: ' + body)
    if pending: raise ValueError('unpaired')
    code = '\n'.join(done) + '\n'
    for name, sig in functions.items():
        if '@' + name + '(' in code and not re.search(r'^declare .*@' + re.escape(name) + r'\(', code, re.M):
            code += 'declare ' + sig.replace(' (', ' @' + name + '(') + '\n'
    code = re.sub(r' "(?:target-(?:cpu|features)|tune-cpu)"="[^"]+"', '', code)
    code = re.sub(r'^target (triple|datalayout).*', '', code, flags=re.M)
    code = re.sub(r'x86_(?:stdcallcc|thiscallcc|fastcallcc) ', '', code)
    if re.search(r'@llvm\.x86\.| asm |\binalloca\b|\bva_arg\b|\bx86_\w+cc\b', code): raise ValueError('something of x86 is left')
    return shifts(code)
