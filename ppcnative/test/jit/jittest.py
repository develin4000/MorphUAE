"""Engine B test: runs guest.bin in unicorn natively (Amiga memory at its
own addresses) and translated by jit.c (libjit.so; chip RAM elsewhere on
the "host"), and compares the results and chip RAM.

Run with the scratch venv's python (unicorn): python jittest.py
"""
import ctypes, struct, sys, os
from unicorn import *
from unicorn.ppc_const import *

HERE = os.path.dirname(os.path.abspath(__file__))
CARD, CARD_SIZE = 0x2dd30000, 0x1000000
CODE = 0x2dd40000
CHIP_HOST = 0x50000000          # where chip RAM is on the "host" (translated)
CHIP_SIZE = 0x200000
CACHE, CACHE_SIZE = 0x60000000, 0x400000
INTERNAL = []
TABLE = 0x61000000
SLOW, NATIVE0, EXIT, ABORT = 0x70000000, 0x71000000, 0x72000000, 0x73000000
STACK = CARD + 0xf00000
OUT = CARD + 0x200000          # results, card memory (away from the code)
R2SLOT = OUT + 0x104            # the guest's r2 (translated)
EMUL = 0x0e0e0e0e               # r2 of host code (MorphOS's EmulHandle)
LIBBASE = CARD + 0x20000 + 400  # fake WarpOS base: JMP at -300
CHIPBLOCK = 0x8000              # Amiga address of the test's chip block

def chip_pattern():
    return bytes(((i * 7 + (i >> 8) * 13) & 0xff) for i in range(CHIP_SIZE))

def setup(translated):
    uc = Uc(UC_ARCH_PPC, UC_MODE_PPC32 | UC_MODE_BIG_ENDIAN)
    uc.mem_map(CARD, CARD_SIZE)
    if translated:
        uc.mem_map(CHIP_HOST, CHIP_SIZE)
        uc.mem_write(CHIP_HOST, chip_pattern())
    else:
        uc.mem_map(0, CHIP_SIZE)
        uc.mem_write(0, chip_pattern())
    for a in (SLOW, NATIVE0, EXIT, ABORT):
        uc.mem_map(a, 0x1000)
    uc.mem_write(CODE, open(os.path.join(HERE, 'guest.bin'), 'rb').read())
    uc.mem_write(LIBBASE - 300, struct.pack('>HI', 0x4ef9, NATIVE0))
    # enable the FPU (MSR[FP])
    uc.reg_write(UC_PPC_REG_MSR, uc.reg_read(UC_PPC_REG_MSR) | 0x2000)
    return uc

def chip_addr(translated, a):
    return (CHIP_HOST if translated else 0) + a

def run(translated, mode=0):
    uc = setup(translated)
    state = {'exit': False, 'abort': False, 'natives': 0, 'slow': 0}
    j = None
    if translated:
        uc.mem_map(CACHE, CACHE_SIZE)
        uc.mem_map(TABLE, 0x40000)
        table = []
        for page in range(65536):
            a = page << 16
            if a < CHIP_SIZE:
                table.append((CHIP_HOST - 0) & 0xffffffff)
            elif CARD <= a < CARD + CARD_SIZE:
                table.append(0)
            else:
                table.append((-a) & 0xffffffff)
        uc.mem_write(TABLE, struct.pack('>65536I', *table))
        lib = ctypes.CDLL(os.path.join(HERE, 'libjit.so'))
        RD = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.c_uint32)
        WR = ctypes.CFUNCTYPE(None, ctypes.c_uint32, ctypes.c_uint32)
        FL = ctypes.CFUNCTYPE(None, ctypes.c_uint32, ctypes.c_uint32)
        LG = ctypes.CFUNCTYPE(None, ctypes.c_char_p, ctypes.c_uint32, ctypes.c_uint32)
        cbs = (RD(lambda a: struct.unpack('>I', uc.mem_read(a, 4))[0]),
               WR(lambda a, v: uc.mem_write(a, struct.pack('>I', v))),
               FL(lambda a, n: uc.ctl_remove_cache(a, a + n) if hasattr(uc, 'ctl_remove_cache') else None),
               LG(lambda t, a, b: (print('  jit log:', t.decode(), hex(a), hex(b)), b'internal' in t and INTERNAL.append(t))))
        lib.jt_callbacks(*cbs)
        state['cbs'] = cbs
        lib.jt_new.restype = ctypes.c_void_p
        lib.jt_codestart.restype = ctypes.c_uint32
        lib.jt_new.argtypes = [ctypes.c_uint32] * 7
        j = ctypes.c_void_p(lib.jt_new(CACHE, CACHE_SIZE, TABLE, SLOW, 0x12345678, 0x0e0e0e0e, ABORT))
        lib.jt_native(j, EXIT)
        lib.jt_native(j, NATIVE0)
        uc.mem_write(OUT + 0x100, struct.pack('>I', 0xabcd))
        lib.jt_abortsp(j, OUT + 0x100)
        lib.jt_r2slot(j, R2SLOT)
        assert lib.jit_init(j)
        # blocks far from the fixed part (as in a big cache on the card):
        # catches branches that only reach 32 KB
        lib.jt_far(j, 0x200000)
        lib.jit_translate.restype = ctypes.c_uint32
        entry = lib.jit_translate(j, CODE)
        assert entry, 'entry not translated'
    else:
        entry = CODE

    def hook(uc, address, size, user):
        if address == SLOW:
            state['slow'] += 1
            lib.jit_slow(j, uc.reg_read(UC_PPC_REG_4))
            uc.reg_write(UC_PPC_REG_PC, uc.reg_read(UC_PPC_REG_LR))
        elif address == NATIVE0:
            state['natives'] += 1
            if translated and uc.reg_read(UC_PPC_REG_2) != EMUL:
                state['badr2'] = state.get('badr2', 0) + 1
            a, b = uc.reg_read(UC_PPC_REG_4), uc.reg_read(UC_PPC_REG_5)
            uc.reg_write(UC_PPC_REG_3, (a * 3 + b) & 0xffffffff)
            for r in range(6, 13):      # a host function may change volatiles
                uc.reg_write(getattr(sys.modules['unicorn.ppc_const'], 'UC_PPC_REG_%d' % r), 0xdead0000 + r)
            uc.reg_write(UC_PPC_REG_PC, uc.reg_read(UC_PPC_REG_LR))
        elif address == EXIT:
            state['exit'] = True
            uc.emu_stop()
        elif address == ABORT:
            state['abort'] = True
            uc.emu_stop()
    for a in (SLOW, NATIVE0, EXIT, ABORT):
        uc.hook_add(UC_HOOK_CODE, hook, begin=a, end=a + 3)
    if os.environ.get('BENCH'):
        # instruction counts: guest code (native run) or code cache (translated),
        # split into blocks and the fixed part (dispatchers, slow path)
        def count(uc, address, size, user):
            if not translated:
                key = 'guest'
            elif CACHE <= address < CACHE + CACHE_SIZE:
                key = 'fixed' if address < state['codeStart'] else 'blocks'
            else:
                key = 'other'
            state[key] = state.get(key, 0) + 1
        if translated:
            state['codeStart'] = lib.jt_codestart(j)
        def countBlock(uc, address, size, user):
            k = 'tb_guest' if not translated else ('tb_fixed' if CACHE <= address < state['codeStart'] else 'tb_blocks')
            state[k] = state.get(k, 0) + size // 4
        uc.hook_add(UC_HOOK_CODE, count, begin=1, end=0)
        uc.hook_add(UC_HOOK_BLOCK, countBlock, begin=1, end=0)
    if translated and os.environ.get('R2EVERY'):
        # slow: r2 must be the EmulHandle at every translated instruction
        def every(uc, address, size, user):
            state['cacheInsns'] = state.get('cacheInsns', 0) + 1
            if uc.reg_read(UC_PPC_REG_2) != EMUL:
                state['badr2'] = state.get('badr2', 0) + 1
                if 'badAt' not in state:
                    state['badAt'] = (hex(address), hex(uc.reg_read(UC_PPC_REG_2)),
                                      hex(struct.unpack('>I', uc.mem_read(address, 4))[0]))
        uc.hook_add(UC_HOOK_CODE, every, begin=CACHE, end=CACHE + CACHE_SIZE)

    sp = STACK - 64
    uc.mem_write(sp, b'\0' * 4)
    uc.reg_write(UC_PPC_REG_1, sp)
    uc.reg_write(UC_PPC_REG_3, OUT)
    uc.reg_write(UC_PPC_REG_4, CHIPBLOCK)
    uc.reg_write(UC_PPC_REG_5, LIBBASE)
    uc.reg_write(UC_PPC_REG_6, mode)
    uc.reg_write(UC_PPC_REG_LR, EXIT)
    if translated:
        uc.reg_write(UC_PPC_REG_2, EMUL)        # host r2; the guest's is in the slot
        lib.jit_set_r2(j, 0x2dd70000)   # the slot and its host address
    else:
        uc.reg_write(UC_PPC_REG_2, 0x2dd70000)  # a TOC value the code keeps
    error = None
    try:
        uc.emu_start(entry, EXIT + 0x100, count=20_000_000)
    except UcError as e:
        error = '%s at pc %08x' % (e, uc.reg_read(UC_PPC_REG_PC))
    out = struct.unpack('>27I', uc.mem_read(OUT, 108))
    chip = bytes(uc.mem_read(chip_addr(translated, 0), CHIP_SIZE))
    regs = {r: uc.reg_read(getattr(sys.modules['unicorn.ppc_const'], 'UC_PPC_REG_%d' % r)) for r in (1, 2, 3, 13, 14, 31)}
    regs['guest2'] = struct.unpack('>I', uc.mem_read(R2SLOT, 4))[0] if translated else regs[2]
    if translated:
        state['blocks'] = lib.jt_blocks(j)
        state['depth'] = lib.jt_depth(j)
    return dict(out=out, chip=chip, error=error, regs=regs, **state)

def main():
    failures = 0
    def check(ok, what):
        nonlocal failures
        print('ok  ' if ok else 'FAIL', what)
        if not ok:
            failures += 1

    if os.environ.get('BENCH'):
        for mode in (0, 4):
            nat, tra = run(False, mode), run(True, mode)
            g = nat.get('guest', 0); b = tra.get('blocks', 0); f = tra.get('fixed', 0)
            print('  tb:', {k: v for k, v in list(nat.items()) + list(tra.items()) if k.startswith('tb_')}, 'codeStart', hex(tra.get('codeStart', 0)))
            print('BENCH mode %d: guest %d, translated %d (blocks %d + fixed %d) = %.2fx, slow paths %d'
                  % (mode, g, b + f, b, f, (b + f) / max(g, 1), tra['slow']))
        return 0
    native = run(False)
    print('native:', native['error'] or 'exit', [hex(v) for v in native['out'][:20]])
    tr = run(True)
    print('translated:', tr['error'] or 'exit', [hex(v) for v in tr['out'][:20]],
          'blocks', tr.get('blocks'), 'slow paths', tr['slow'], 'native calls', tr['natives'])
    if tr.get('badAt'):
        print('first r2 != EmulHandle at', tr['badAt'], 'count', tr['badr2'])
    check(native['exit'] and native['regs'][3] == 0x600d, 'native run returns 0x600d')
    check(tr['exit'] and not tr['error'], 'translated run reaches the exit')
    check(tr['regs'][3] == 0x600d, 'translated run returns 0x600d (r3)')
    names = ['fib', 'function pointers', 'jump table', 'chip words', 'chip bytes', 'update forms',
             'chip list', 'card list', 'heavy loop', 'floating point', 'WarpOS call',
             'WarpOS call 2', 'absolute address 4', 'chip copy', 'lmw/stmw', 'guest r2', 'LR after a host call',
             'lswi/lswx memcpy (chip RAM)', 'lswx registers, odd lswi/stswi', 'lswx 36 bytes (CPU)',
             'divw/divwu', 'divw undefined (CPU)', 'CTR loop around blrl']
    for i, n in enumerate(names):
        if i == 21:
            continue        # checked against the 604 result below
        check(native['out'][i] == tr['out'][i], 'out[%d] %s: %08x' % (i, n, tr['out'][i]))
    # divw by 0: 0 (positive) / -1 (negative), Rc: cr0 GT=0x4, EQ=0x2, LT=0x8 (top nibble)
    exp604 = (0 ^ 0x20000000) ^ ((0xffffffff ^ 0x80000000) << 4 & 0xffffffff) ^ ((0 ^ 0x20000000) * 3) \
        ^ (0xffffffff * 5 & 0xffffffff) ^ 0
    check(tr['out'][21] == exp604 & 0xffffffff, 'divide by zero / overflow gives the 604 result: %08x (want %08x, CPU %08x)'
          % (tr['out'][21], exp604 & 0xffffffff, native['out'][21]))
    # the test's host function clobbers r6-r12 (as C code may); translated,
    # engine B puts them back as a real card's library does
    check(tr['out'][23] == 7, 'r0, r6, r12 kept across a WarpOS call: %x (want 7; CPU with the fake host function %x)'
          % (tr['out'][23], native['out'][23]))
    # single-precision maths with non-single inputs: the exact result
    # rounded to double, then to single (604e-like; engine B: double + frsp)
    from fractions import Fraction
    a, b, c = 1.0000001234567, 3.1415926535897, 0.33333333333331
    single = lambda x: struct.unpack('>I', struct.pack('>f', float(x)))[0]
    want = [single(a * b), single(Fraction(a) * Fraction(b) + Fraction(c)), single(c / b)]
    check(list(tr['out'][24:27]) == want, 'fmuls/fmadds/fdivs on double inputs: %s (want %s, CPU %s)'
          % ([hex(x) for x in tr['out'][24:27]], [hex(x) for x in want], [hex(x) for x in native['out'][24:27]]))
    check(native['chip'] == tr['chip'], 'chip RAM the same after both runs')
    check(tr['regs']['guest2'] == 0x2dd70000 and tr['regs'][1] == STACK - 64, "r1 and the guest's r2 kept")
    check(tr['regs'][2] == EMUL and not tr.get('badr2'), 'r2 is the EmulHandle in host calls and at the end'
          + (' and at all %d translated instructions' % tr.get('cacheInsns', 0) if os.environ.get('R2EVERY') else ''))

    crash = run(True, mode=1)
    print('custom chip access:', crash['error'])
    check(crash['error'] is not None and 'UNMAPPED' in crash['error'], 'a custom chip access faults (unmapped host page)')

    bad = run(True, mode=2)
    check(bad['abort'] and bad['regs'][14] == 0xabcd, 'a jump to non-memory aborts the RunPPC (r14 from abortSPAt)')

    spin = run(True, mode=3)
    check(spin['exit'] and spin['out'][0] == 300000 and spin['out'][1] == 299999,
          'wostest SPIN loop: 300000 rounds (%s, out %x %x)' % (spin['error'], spin['out'][0], spin['out'][1]))

    if INTERNAL:
        failures += 1
        print('FAIL jit internal errors:', len(INTERNAL))
    print('%d failed' % failures if failures else 'all passed')
    return failures

if __name__ == '__main__':
    sys.exit(1 if main() else 0)
