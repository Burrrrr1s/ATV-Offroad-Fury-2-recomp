# VU1 disassembler: walks the DMA chain / VIF packet at guest addresses in the game ELF and prints the microcode (MPG) it loads
# and its other VIF codes.
#   python vudis.py <elf> <hex address>...
import struct, sys

XYZW = 'xyzw'


def dst(i):
    d = (i >> 21) & 15
    return ''.join(c for k, c in enumerate(XYZW) if d & (8 >> k))


def s11(i):
    v = i & 0x7ff
    return v - 0x800 if v & 0x400 else v


def upper(i):
    d, ft, fs, fd, fn = dst(i), (i >> 16) & 31, (i >> 11) & 31, (i >> 6) & 31, i & 63
    if fn < 0x3c:
        if fn < 0x1c:
            n = ['add', 'sub', 'madd', 'msub', 'max', 'mini', 'mul'][fn >> 2]
            return f'{n}{XYZW[fn & 3]}.{d} vf{fd}, vf{fs}, vf{ft}{XYZW[fn & 3]}'
        t = {0x1c: 'mulq', 0x1d: 'maxi', 0x1e: 'muli', 0x1f: 'minii', 0x20: 'addq', 0x21: 'maddq', 0x22: 'addi', 0x23: 'maddi',
             0x24: 'subq', 0x25: 'msubq', 0x26: 'subi', 0x27: 'msubi', 0x28: 'add', 0x29: 'madd', 0x2a: 'mul', 0x2b: 'max',
             0x2c: 'sub', 0x2d: 'msub', 0x2e: 'opmsub', 0x2f: 'mini'}.get(fn)
        if not t:
            return f'?up {i:08x}'
        r = 'Q' if t[-1] == 'q' else 'I' if fn in (0x1d, 0x1e, 0x1f, 0x22, 0x23, 0x26, 0x27) else f'vf{ft}'
        return f'{t}.{d} vf{fd}, vf{fs}, {r}'
    o = ((i >> 4) & 0x7c) | (i & 3)
    if o < 0x10:
        return f"{['adda', 'suba', 'madda', 'msuba'][o >> 2]}{XYZW[o & 3]}.{d} ACC, vf{fs}, vf{ft}{XYZW[o & 3]}"
    if 0x18 <= o < 0x1c:
        return f'mula{XYZW[o & 3]}.{d} ACC, vf{fs}, vf{ft}{XYZW[o & 3]}'
    if 0x10 <= o < 0x18:
        return f"{'itof' if o < 0x14 else 'ftoi'}{[0, 4, 12, 15][o & 3]}.{d} vf{ft}, vf{fs}"
    if o == 0x1d:
        return f'abs.{d} vf{ft}, vf{fs}'
    if o == 0x1f:
        return f'clipw vf{fs}, vf{ft}w'
    if o == 0x2f:
        return ''
    t = {0x1c: 'mulaq', 0x1e: 'mulai', 0x20: 'addaq', 0x21: 'maddaq', 0x22: 'addai', 0x23: 'maddai', 0x24: 'subaq',
         0x25: 'msubaq', 0x26: 'subai', 0x27: 'msubai', 0x28: 'adda', 0x29: 'madda', 0x2a: 'mula', 0x2c: 'suba', 0x2d: 'msuba',
         0x2e: 'opmula'}.get(o)
    if not t:
        return f'?up {i:08x}'
    r = 'Q' if t[-1] == 'q' else 'I' if t[-1] == 'i' else f'vf{ft}'
    return f'{t}.{d} ACC, vf{fs}, {r}'


def lower(i, pc):
    op, it, si, d = i >> 25, (i >> 16) & 31, (i >> 11) & 31, dst(i)
    imm15 = ((i >> 10) & 0x7800) | (i & 0x7ff)
    imm12 = ((i >> 10) & 0x800) | (i & 0x7ff)
    imm24 = i & 0xffffff
    t = (pc + 8 + s11(i) * 8) & 0x3fff
    v, w = it & 15, si & 15
    f = {0x00: lambda: f'lq.{d} vf{it}, {s11(i)}(vi{w})', 0x01: lambda: f'sq.{d} vf{si}, {s11(i)}(vi{v})',
         0x04: lambda: f'ilw.{d} vi{v}, {s11(i)}(vi{w})', 0x05: lambda: f'isw.{d} vi{v}, {s11(i)}(vi{w})',
         0x08: lambda: f'iaddiu vi{v}, vi{w}, {imm15:#x}', 0x09: lambda: f'isubiu vi{v}, vi{w}, {imm15:#x}',
         0x10: lambda: f'fceq vi1, {imm24:06x}', 0x11: lambda: f'fcset {imm24:06x}', 0x12: lambda: f'fcand vi1, {imm24:06x}',
         0x13: lambda: f'fcor vi1, {imm24:06x}', 0x14: lambda: f'fseq vi{v}, {imm12:03x}', 0x15: lambda: f'fsset {imm12:03x}',
         0x16: lambda: f'fsand vi{v}, {imm12:03x}', 0x17: lambda: f'fsor vi{v}, {imm12:03x}',
         0x18: lambda: f'fmeq vi{v}, vi{w}', 0x1a: lambda: f'fmand vi{v}, vi{w}', 0x1b: lambda: f'fmor vi{v}, vi{w}',
         0x1c: lambda: f'fcget vi{v}', 0x20: lambda: f'b {t:04x}', 0x21: lambda: f'bal vi{v}, {t:04x}',
         0x24: lambda: f'jr vi{w}', 0x25: lambda: f'jalr vi{v}, vi{w}', 0x28: lambda: f'ibeq vi{v}, vi{w}, {t:04x}',
         0x29: lambda: f'ibne vi{v}, vi{w}, {t:04x}', 0x2c: lambda: f'ibltz vi{w}, {t:04x}',
         0x2d: lambda: f'ibgtz vi{w}, {t:04x}', 0x2e: lambda: f'iblez vi{w}, {t:04x}', 0x2f: lambda: f'ibgez vi{w}, {t:04x}'}
    if op in f:
        return f[op]()
    if op != 0x40:
        return f'?lo {i:08x}'
    fn, idd = i & 63, (i >> 6) & 15
    if fn in (0x30, 0x31, 0x34, 0x35):
        return f"{ {0x30: 'iadd', 0x31: 'isub', 0x34: 'iand', 0x35: 'ior'}[fn]} vi{idd}, vi{w}, vi{v}"
    if fn == 0x32:
        k = (i >> 6) & 31
        return f'iaddi vi{v}, vi{w}, {k - 32 if k & 16 else k}'
    o = ((i >> 4) & 0x7c) | (i & 3)
    a, b = XYZW[(i >> 21) & 3], XYZW[(i >> 23) & 3]
    f = {0x30: lambda: f'move.{d} vf{it}, vf{si}' if i & 0x1ff800 or d else '', 0x31: lambda: f'mr32.{d} vf{it}, vf{si}',
         0x34: lambda: f'lqi.{d} vf{it}, (vi{w}++)', 0x35: lambda: f'sqi.{d} vf{si}, (vi{v}++)',
         0x36: lambda: f'lqd.{d} vf{it}, (--vi{w})', 0x37: lambda: f'sqd.{d} vf{si}, (--vi{v})',
         0x38: lambda: f'div Q, vf{si}{a}, vf{it}{b}', 0x39: lambda: f'sqrt Q, vf{it}{b}',
         0x3a: lambda: f'rsqrt Q, vf{si}{a}, vf{it}{b}', 0x3b: lambda: 'waitq', 0x3c: lambda: f'mtir vi{v}, vf{si}{a}',
         0x3d: lambda: f'mfir.{d} vf{it}, vi{w}', 0x3e: lambda: f'ilwr.{d} vi{v}, (vi{w})', 0x3f: lambda: f'iswr.{d} vi{v}, (vi{w})',
         0x40: lambda: f'rnext.{d} vf{it}', 0x41: lambda: f'rget.{d} vf{it}', 0x42: lambda: f'rinit vf{si}{a}',
         0x43: lambda: f'rxor vf{si}{a}', 0x64: lambda: f'mfp.{d} vf{it}', 0x68: lambda: f'xtop vi{v}', 0x69: lambda: f'xitop vi{v}',
         0x6c: lambda: f'xgkick vi{w}', 0x7b: lambda: 'waitp'}
    return f[o]() if o in f else f'efu{o:02x} vf{si}'


def disasm(code, at):
    pairs = [struct.unpack_from('<II', code, k) for k in range(0, len(code) - 7, 8)]
    for k, (lo, up) in enumerate(pairs):
        pc = at + k * 8
        fl = ''.join(c for c, b in (('I', 31), ('E', 30), ('M', 29), ('D', 28), ('T', 27)) if up >> b & 1)
        l = f'loi {struct.unpack("<f", struct.pack("<I", lo))[0]:g}' if up >> 31 else lower(lo, pc)
        print(f'  {pc:04x} {fl:2} {upper(up):44} | {l}')


def main():
    e = open(sys.argv[1], 'rb').read()
    phoff, phnum = struct.unpack_from('<I', e, 0x1c)[0], struct.unpack_from('<H', e, 0x2c)[0]
    segs = [struct.unpack_from('<8I', e, phoff + 32 * k) for k in range(phnum)]

    def rd(a, n):
        for s in segs:
            if s[0] == 1 and s[2] <= a < s[2] + s[4]:
                return e[s[1] + a - s[2]:s[1] + a - s[2] + n]
        raise SystemExit(f'{a:08x}: not in the file')

    def vif(words, where):
        i = 0
        while i < len(words):
            c = words[i]
            i += 1
            cmd, num, imm = (c >> 24) & 0x7f, (c >> 16) & 255, c & 0xffff
            if cmd == 0:
                continue
            if cmd == 0x4a:
                n = (num or 256) * 2
                print(f'{where}: MPG at {imm * 8:04x}, {n * 4:#x} bytes')
                disasm(struct.pack(f'<{len(words[i:i + n])}I', *words[i:i + n]), imm * 8)
                i += n
                continue
            extra = {0x20: 1, 0x30: 4, 0x31: 4}.get(cmd, 0)
            if cmd in (0x50, 0x51):
                extra = (imm or 65536) * 4
            if cmd >= 0x60:
                vn, vl = (cmd >> 2) & 3, cmd & 3
                extra = ((num or 256) * (16 if vn == vl == 3 else (vn + 1) * (32 >> vl)) + 31) // 32
            print(f'{where}: VIF {c:08x} ' + ' '.join(f'{x:08x}' for x in words[i:i + min(extra, 48)]))
            i += extra

    for arg in sys.argv[2:]:
        a = int(arg, 16)
        print(f'==== {a:08x}')
        stack = []
        for _ in range(64):
            t0, t1, t2, t3 = struct.unpack('<4I', rd(a, 16))
            qwc, tid, addr = t0 & 0xffff, (t0 >> 28) & 7, t1 & 0x7ffffff0
            print(f'-- dma tag at {a:08x}: id {tid} qwc {qwc} addr {addr:08x} vif {t2:08x} {t3:08x}')
            src = addr if tid in (0, 3, 4) else a + 16
            w = list(struct.unpack(f'<{qwc * 4}I', rd(src, qwc * 16))) if qwc else []
            vif([t2, t3] + w, f'{src:08x}')
            if tid in (0, 7) or (tid == 6 and not stack):
                break
            nxt = a + 16 + (0 if tid in (3, 4) else qwc * 16)
            if tid == 2:
                nxt = addr
            elif tid == 5:
                stack.append(nxt)
                nxt = addr
            elif tid == 6:
                nxt = stack.pop()
            a = nxt


main()
