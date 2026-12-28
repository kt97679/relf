#!/usr/bin/env python3
"""tools/jit-fuzz.py [N] [SEED] [KERNEL] - forth/jit.4's machine code against the bytecode it is made from (Iteration 1018).

N random programs (default 200), each some words that call one another: arithmetic, memory, nested IFs and loops - DO,
?DO, +LOOP, BEGIN - with I, J, LEAVE and UNLOOP EXIT in them, values on the return stack, locals, DOES>, EXECUTE, CATCH
and THROW. Each runs on relf-jit four ways - bytecode; its own words translated; everything; and everything translated
while it runs, from inside whatever is running at that moment - and what they print must be the same. twin-fuzz.py does this
for the engines' primitives, in straight code.

With KERNEL - ./native-kernel - the same programs on it, all of them machine code from native-gen.4, against the C engine (1021). A difference is kept in /tmp/jit-fuzz-SEED-I.4 and told; exits 1."""
import os, random, subprocess, sys
KERNEL = sys.argv[3] if len(sys.argv) > 3 else None
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(ROOT)
N = int(sys.argv[1]) if len(sys.argv) > 1 else 200
SEED = int(sys.argv[2]) if len(sys.argv) > 2 else 1018
OPS = [('+',2,1),('-',2,1),('*',2,1),('AND',2,1),('OR',2,1),('XOR',2,1),('NEGATE',1,1),('INVERT',1,1),('ABS',1,1),('2*',1,1),('2/',1,1),
  ('1+',1,1),('1-',1,1),('CELL+',1,1),('CELLS',1,1),('0=',1,1),('0<',1,1),('=',2,1),('<>',2,1),('<',2,1),('>',2,1),('U<',2,1),('MIN',2,1),('MAX',2,1),
  ('DUP',1,2),('DROP',1,0),('SWAP',2,2),('OVER',2,3),('ROT',3,3),('NIP',2,1),('TUCK',2,3),('2DUP',2,4),('2DROP',2,0),('2SWAP',4,4),
  ('3 PICK',4,5),('1 PICK',2,3),('63 AND LSHIFT',2,1),('7 RSHIFT',1,1),('3 LSHIFT',1,1),('UM*',2,2),('D+',4,2),('ABS 2 OR 0 SWAP UM/MOD',2,2),
  ('ABS 2 OR /MOD',2,2),('ABS 2 OR MOD',2,1),('100 +',1,1),('5 -',1,1),('-3 *',1,1),('255 AND',1,1),('4294967296 +',1,1),('7 =',1,1),('0 >',1,1),
  ('31 AND CELLS BF + @',1,1),('31 AND CELLS BF + !',2,0),('31 AND CELLS BF + +!',2,0),('255 AND BF + C@',1,1),('255 AND BF + C!',2,0),
  ('V1 @',0,1),('V1 !',1,0),('V1 +!',1,0),('V2 @',0,1),('V2 !',1,0),('1 V2 +!',0,0),('V1 @ V2 @ +',0,1),('31 AND AR @',1,1),('31 AND AR !',2,0),
  ('?DUP 0= IF 9 THEN',1,1),('DUP IF 1+ THEN',1,1),('V1 COUNT',0,2),('S" abc" + 1- C@ +',1,1),('DF',1,1),('SP@ @ XOR',2,1)]
class G:
    def __init__(s, r): s.r = r; s.words = []; s.n = 0
    def lit(s):
        r = s.r; x = r.random()
        return str(r.choice([0,1,-1,2,7,8,127,128,-128,-129,255,256,65535,2**31-1,2**31,-2**31-1,2**32,2**63-1]) if x < .4 else r.randrange(-50,50) if x < .8 else r.randrange(-2**63+1,2**63))
    def to(s, d, want):          # from d items to want
        return ' '.join(['DROP'] * (d - want) if d > want else [s.lit() for _ in range(want - d)])
    def block(s, d, size, loops, rs, out, budget):   # code, depth after; loops: 'D' a DO loop, 'R' a value on the return stack, innermost last
        r = s.r; c = []
        for _ in range(size):
            x = r.random(); budget -= 1
            if d > 9: c.append('2DROP'); d -= 2
            if x < .58 or budget < 1:
                o = r.choice(OPS)
                while o[1] > d: c.append(s.lit()); d += 1
                c.append(o[0]); d += o[2] - o[1]
            elif x < .63 and loops[-2:] == ['D','D'] and r.random() < .5: c.append('J'); d += 1
            elif x < .63 and loops and loops[-1] == 'D': c.append('I'); d += 1
            elif x < .67 and loops and loops[-1] == 'R': c.append('R@'); d += 1
            elif x < .75:
                if d < 1: c.append(s.lit()); d += 1
                a, da = s.block(d - 1, r.randrange(1, 4), loops, rs, out, budget // 2)
                if r.random() < .5: c += ['IF', a, s.to(da, d - 1), 'THEN']; d -= 1
                else:
                    b, db = s.block(d - 1, r.randrange(1, 4), loops, rs, out, budget // 2); c += ['IF', a, s.to(da, db), 'ELSE', b, 'THEN']; d = db
            elif x < .83 and len([l for l in loops if l == 'D']) < 3:
                n = r.randrange(0, 5); st = r.randrange(-3, 3); step = r.choice([0,0,0,1,2,3,-1])
                b, db = s.block(d, r.randrange(1, 6), loops + ['D'], rs, out, budget // 2)
                lv = ''
                if r.random() < .3:
                    q = r.random(); lv = 'I %d = IF LEAVE THEN' % (st + 1) if q < .6 else 'I %d = IF %s UNLOOP %s EXIT THEN' % (st + 2, s.to(d, out), 'UNLOOP ' * (len(loops))) if all(l == 'D' for l in loops) else ''
                if step == -1: c += ['%d %d DO' % (st - n, st), lv, b, s.to(db, d), '-%d +LOOP' % r.randrange(1, 3)]
                elif step == 0: c += ['%d %d %s' % (st + n + 1, st, 'DO') if r.random() < .5 else '%d %d ?DO' % (st + n, st), lv, b, s.to(db, d), 'LOOP']
                else: c += ['%d %d ?DO' % (st + n, st), lv, b, s.to(db, d), ('%d +LOOP' % step) if r.random() < .6 else 'V3 @ 1 AND %d + +LOOP' % step]
            elif x < .87:                                       # a counter on the return stack or a variable
                b, db = s.block(d, r.randrange(1, 4), loops + ['R'], rs, out, budget // 2)
                c += ['%d >R BEGIN R@ WHILE' % r.randrange(0, 4), b, s.to(db, d), 'R> 1- >R REPEAT R> DROP']
            elif x < .90 and d > 0:
                b, db = s.block(d - 1, r.randrange(1, 4), loops + ['R'], rs, out, budget // 2); c += ['>R', b, 'R>']; d = db + 1
            elif x < .92: c.append('WARM')
            elif x < .94:
                if d < 1: c.append(s.lit()); d += 1
                c.append('300 = IF %d THROW THEN' % r.randrange(1, 90)); d -= 1
            elif s.words:
                w, i, o = r.choice(s.words)
                while d < i: c.append(s.lit()); d += 1
                k = r.random()
                if k < .6: c.append(w)
                elif k < .8: c.append("['] %s EXECUTE" % w)
                else: c.append("['] %s CATCH DUP V3 +! IF %s %s THEN" % (w, 'DROP ' * i, ' '.join(['5'] * o)))
                d += o - i
        return ' '.join(x for x in c if x), d
    def program(s):
        t = ['CREATE BF 1024 ALLOT BF 1024 0 FILL', 'VARIABLE V1 VARIABLE V2 VARIABLE V3 7 V1 ! 9 V2 ! 1 V3 !', 'VARIABLE L1 VARIABLE L2',
             ': ARR CREATE CELLS ALLOT DOES> SWAP CELLS + ;', '40 ARR AR : AR0 40 0 DO I I * I AR ! LOOP ; AR0', 'DEFER DF : DF1 3 + ; : DF2 V1 @ XOR ; \' DF1 IS DF']
        for k in range(s.r.randrange(2, 7)):
            i, o = s.r.randrange(0, 4), s.r.randrange(0, 4); loc = i >= 2 and s.r.random() < .3
            b, d = s.block(0 if loc else i, s.r.randrange(3, 12), [], 0, o, 24)
            if loc and 'EXIT' not in b:
                b = 'L2 @ L1 @ ' + b; d += 2; h = 'SHADOW{ L1 L2 } '
                b, i = h + b, 2
            elif loc: b, d = s.block(i, 5, [], 0, o, 4)
            s.words.append(('W%d' % k, i, o))
            line = ': W%d %s %s ;' % (k, b, s.to(d, o)); cur = ''
            if KERNEL: line = line.replace('V1 COUNT', 'V1 COUNT NIP 5 SWAP').replace('S" abc"', 'S" abc" NIP 77 SWAP')   # an address is another on another system
            for w in line.replace('S" abc"', 'S"~abc"').replace('SHADOW{ L1 L2 }', 'SHADOW{~L1~L2~}').replace("['] ", "[']~").split(' '):   # the kernel reads 255 characters of a line
                if len(cur) + len(w) > 200: t.append(cur); cur = ''
                cur += w.replace('~', ' ') + ' '
            t.append(cur)
        t.append(": SHOW DEPTH 0 ?DO . LOOP CR ;  ' DF2 IS DF")
        for w, i, o in s.words:
            for _ in range(3): t.append('%s %s' % (' '.join(s.lit() for _ in range(i)), w)); t.append('SHOW')
        t += [': SUM 0 128 0 DO I CELLS BF + @ XOR LOOP . V1 @ . V2 @ . V3 @ . ; SUM CR', 'BYE']
        return t
LIBS = ['S" forth/%s.4" INCLUDED' % f for f in (('extend', 'pool') if KERNEL else ()) + ('safety', 'shadow')]
WARM0, WARM1 = [['VARIABLE WC %d WC ! : WARM WC @ IF 0 WC ! JIT TRANSLATE-ALL THEN ;' % n] for n in (0, 1)]
if KERNEL: WARM0 = ['VARIABLE WC : WARM WC @ DROP ;']
def run(mode, prog):
    src = '\n'.join(LIBS + (WARM1 if mode == 'mid' else WARM0) + prog) + '\n'
    cmd = ['./relf-jit'] if not KERNEL else [KERNEL] if mode == 'native' else ['./relf64', 'forth/kernel64.img']
    try: p = subprocess.run(cmd, input=src.encode(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=20, env=dict(os.environ, RELF_JIT='0' if mode == 'mid' else mode))
    except subprocess.TimeoutExpired: return 'timeout'
    out = p.stdout.decode('latin-1').replace('\r', '')
    if KERNEL: out = '\n'.join(l for l in out.split('\n') if 'Redefining' not in l)
    return out + 'status %d' % p.returncode
bad = und = lines = 0
for k in range(N):
    prog = G(random.Random(SEED * 100003 + k)).program(); want = run('0', prog)
    if any(x in want for x in ('ndefined', 'not unique', 'compile only', 'Not found')): und += 1
    lines += sum(1 for l in want.split('\n') if l.strip() and l.strip() != 'OK')
    for m in ('native',) if KERNEL else ('2', '1', 'mid'):
        got = run(m, prog)
        if got != want:
            bad += 1; f = '/tmp/jit-fuzz-%d-%d.4' % (SEED, k); open(f, 'w').write('\n'.join(LIBS + WARM0 + prog) + '\n')
            w, g = want.split('\n'), got.split('\n'); i = next((i for i in range(min(len(w), len(g))) if w[i] != g[i]), min(len(w), len(g)))
            if bad <= 5: print('FAIL %s, RELF_JIT=%s: line %d of the output: want %r, got %r' % (f, m, i, w[i:i+1], g[i:i+1]))
            break
print('jit-fuzz: %d programs, %d failures (seed %d; %d lines compared%s)' % (N, bad, SEED, lines, ', %d with a word undefined' % und if und else ''))
sys.exit(1 if bad or und else 0)
