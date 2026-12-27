#!/usr/bin/env python3
r"""tools/cm-fuzz.py [N] [SEED] [--keep DIR] - rill3 fuzzed by mutation (Iteration 1008).

The shell has eight fuzzers and Forth two; rill3 had none. This cuts up the scripts of tests/cm/scripts and the prompt's
sessions - words, brackets, whole lines - recombines them and puts in awkward values: most are refused as they are read,
so they try the reader. The other half are sessions made from a grammar - values of every kind, every operation, blocks
that capture, pipes, loops, captures - given to the prompt, where an error ends its line and not the run: those try the
runtime. Each runs on the C engine, on the assembly engine and as native code (./rill3-native, ./rill3-jit, where they are
built). What it reports:

  FAULT    a fault of the system's, not an error of the language's: a signal, status 70, or a message that is the
           engine's or Forth's ("segmentation fault", "Stack error", "Undefined word", "error -9") - rill3's own
           errors all begin `cm: ` and say what is wrong in the script's terms
  DIFFER   the engines print different things, twice running - one of them is wrong, whichever it is

A mutant that runs on is stopped and counted: a mutated `while` may well be endless. A script that calls `forth` is not
used - Forth's errors are its own - nor one that prints a process's number or the time. Run as an ordinary user when
started as root, in an empty directory, with a PATH of harmless programs only, under limits of memory, time and files.
The seed makes a run repeatable; --keep DIR writes each finding there as a script. Exit status 1 if anything is found.
"""
import os, random, re, resource, shutil, signal, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
args = sys.argv[1:]
KEEP = None
if '--keep' in args:
    i = args.index('--keep'); KEEP = os.path.abspath(args[i + 1]); del args[i:i + 2]; os.makedirs(KEEP, exist_ok=True)
N = int(args[0]) if args else 2000
SEED = int(args[1]) if len(args) > 1 else 1
rnd = random.Random(SEED)
IMG = os.environ.get('CM_IMAGE', ROOT + '/kernel64-cm.img')
ENGINES = [('relf64', [ROOT + '/relf64', IMG]), ('relfasm64', [ROOT + '/relfasm64', IMG]), ('native', [ROOT + '/rill3-native']),
           ('jit', [ROOT + '/rill3-jit'])]
ENGINES = [(n, c) for n, c in ENGINES if all(os.path.exists(p) for p in c)]
SAFE = 'cat printf echo tr grep sed head tail sort uniq wc test [ seq yes expr true false ls env cut paste basename dirname tee sleep'.split()

TOKEN = re.compile(r"""'[^'\n]*'|"(?:\\.|[^"\\\n])*"|\$\(\(|\)\)|[$@]\(|[$@]?[A-Za-z_][A-Za-z_0-9-]*|-?\d+|&&|\|\||2>&1|&>|>>|<<|2>>|2>|:[a-z]+|\s*\n|[ \t]+|.""")
AWKWARD = ['""', "''", '0', '-1', '1', '9223372036854775807', '-9223372036854775808', '99999999999999999999', '[]', '[:]',
           '[[]]', '{ }', 'true', 'false', '"\\n"', "' '", '"\xc3\xa9"', "'\xd0\xb6'", "'\xff'", '1.5', '-0', '01', '$x', '$l', '$m', '$status',
           '$args', '$env', '@l', '@[]', '$([])', '@(put)', '$(put)', '$(( 1 ))', '[1 2 3][-1]', '[a: 1][a]', ':count', ':slice',
           ':set', ':del', ':append', ':with', ':split', ':join', ':merge', ':match', ':has', ':get', ':keys', ':upper', '|', '&',
           ';', '&&', '||', '!', '\\', '#', '(', ')', '{', '}', '[', ']', '<< END', "<< 'END'", '\nEND\n', 'return', 'break', 'continue',
           "'" + 'a' * 300 + "'", '"' + 'b' * 5000 + '"', 'case', 'each v', 'trap', 'exit', 'wait', 'source', 'read x', 'glob *']
UNSTABLE = re.compile(r'\bforth\b|\bdate\b|\$job\b|\bps\b|/proc|\bkill\b|\bsh\b|\bpid\b|\bsleep [1-9]')


def corpus():
    d = ROOT + '/tests/cm/'
    out = []
    for sub, ext in (('scripts', '.cm'), ('prompt', '.in')):
        for f in sorted(os.listdir(d + sub)):
            if not f.endswith(ext): continue
            t = open(d + sub + '/' + f, encoding='latin-1').read()
            if UNSTABLE.search(t) or len(t) > 6000: continue
            out.append(t.replace('/tmp/', './'))
    return out


TEXTS = corpus()
TOKS = [TOKEN.findall(t) for t in TEXTS]
LINES = [l for t in TEXTS for l in t.split('\n') if l.strip() and not l.lstrip().startswith('#')]


def tok():
    t = rnd.choice(TOKS)
    return rnd.choice(t) if t else ' '


def mutant():
    k = rnd.randrange(10)
    if k < 6:
        t = list(rnd.choice(TOKS))
        if len(t) > 160:                                            # a piece of a long one: more of it runs
            i = rnd.randrange(len(t) - 120); t = t[i:i + 120]
        for _ in range(rnd.choice((1, 1, 2, 3, 5))):
            if not t: break
            i = rnd.randrange(len(t)); m = rnd.randrange(8)
            if m == 0: del t[i]
            elif m == 1: t.insert(i, tok())
            elif m == 2: t[i] = tok()
            elif m == 3: t.insert(i, ' ' + rnd.choice(AWKWARD) + ' ')
            elif m == 4: t[i] = rnd.choice(AWKWARD)
            elif m == 5: j = rnd.randrange(len(t)); t[i], t[j] = t[j], t[i]
            elif m == 6: j = min(len(t), i + rnd.randrange(1, 12)); t[i:i] = t[i:j]
            else: del t[i:i + rnd.randrange(1, 8)]
        return ''.join(t)
    if k < 9:                                                       # lines of several scripts
        ls = [rnd.choice(LINES) for _ in range(rnd.randrange(2, 14))]
        pre = ['var x 5', 'var l [3 1 2]', 'var m [a: 1  b: [2 3]]', 'var f {|x| put $x }', 'var s "a b"']
        return '\n'.join(pre[:rnd.randrange(6)] + ls) + '\n'
    t = list(rnd.choice(TEXTS))                                     # bytes
    for _ in range(rnd.randrange(1, 6)):
        if t: t[rnd.randrange(len(t))] = chr(rnd.choice((rnd.randrange(32, 127), 10, rnd.randrange(256))))
    return ''.join(t)


OPS = ':count :keys :upper :lower'.split()
OPS1 = ':has :join :merge :with :split :match :append :del'.split()
NAMES = ['x', 'y', 'l', 'm', 't', 'n']


def idx(d): return rnd.choice(['0', '-1', '1', '5', 'a', 'k', '$x', '$n', '"a b"', '$(( $n - 1 ))', '-9223372036854775808'])


def arith(d):
    k = rnd.randrange(9)
    if d <= 0 or k < 3: return rnd.choice(['1', '0', '7', '$n', '$x', '$l[0]', '"5"', "'a'", '-3', '9223372036854775807', '$(put 4)', '$(sq 3)', '$m[a]', '$($l :count)'])
    if k == 3: return '(' + arith(d - 1) + ')'
    if k == 4: return rnd.choice('!-') + arith(d - 1)
    return arith(d - 1) + ' ' + rnd.choice(['+', '-', '*', '/', '%', '==', '!=', '<', '<=', '>', '>=', '&&', '||']) + ' ' + arith(d - 1)


def val(d=2):
    k = rnd.randrange(16)
    if d <= 0 or k < 4: return rnd.choice(['1', '0', '-7', 'a', 'b', "'a b'", "''", 'true', 'false', '$x', '$y', '$n', '$t', '$l', '$m', '$f', '$status', '"é"', "'x*'"])
    if k == 4: return '$' + rnd.choice(NAMES) + '[' + idx(d) + ']' + (('[' + idx(d) + ']') if rnd.random() < .3 else '')
    if k == 5: return '$(( ' + arith(2) + ' ))'
    if k in (6, 7): return '$(' + cmd(d - 1) + ')' + ('[' + idx(d) + ']' if rnd.random() < .2 else '')
    if k == 8: return '@(' + cmd(d - 1) + ')'
    if k in (9, 10): return '[' + ' '.join(val(d - 1) for _ in range(rnd.randrange(5))) + ']' + ('[' + idx(d) + ']' if rnd.random() < .2 else '')
    if k == 11: return '[' + '  '.join(q + ': ' + val(d - 1) for q in rnd.sample(['a', 'k', '"a b"', '1', 'true', 'zz'], rnd.randrange(1, 4))) + ']'
    if k == 12: return '"' + rnd.choice(['', 'v=', '\\n', '\\t\\"', 'é ']) + rnd.choice(['$x', '${t}s', '$l[0]', '$m', '$(' + cmd(d - 1) + ')', '$(( ' + arith(1) + ' ))']) + '"'
    if k == 13: return blk(d - 1)
    if k == 14: return '@' + rnd.choice(['l', 'm', 'x', '[1 2]', 'args'])
    return rnd.choice(["'" + 'z' * 300 + "'", '$l[-1]', '$env[PATH]', '$args', '01', '1.5'])


def blk(d, params=None):
    p = rnd.choice(['', '', '|v| ', '|v w| ']) if params is None else params
    return '{' + p + ('' if p else ' ') + '; '.join(cmd(d) for _ in range(rnd.randrange(1, 4))) + ' }'


def op(d):
    v = rnd.choice(['$x', '$y', '$l', '$l', '$m', '$m', '$t', '$t', '$env', '"$x"', '[1 2 3]', '[a: 1]', "'a,b,c'", '$l[0]', '$m[a]'])
    k = rnd.randrange(6)
    if k == 0: return v + ' ' + rnd.choice(OPS)
    if k < 3: return v + ' ' + rnd.choice(OPS1) + ' ' + val(d - 1)
    if k == 3: return v + ' :slice ' + rnd.choice(['0', '1', '-1', '$n', '9']) + rnd.choice(['', ' 0', ' 2', ' -1', ' 99'])
    if k == 4: return v + ' :get ' + idx(d) + ' ' + val(d - 1)
    return v + ' :set ' + idx(d) + ' ' + val(d - 1)


def cond(d): return rnd.choice(['$(( ' + arith(2) + ' ))', op(d), 'true', 'false', '$x', cmd(d - 1), '! ' + op(d)])


def cmd(d=2):
    k = rnd.randrange(24)
    if d <= 0 or k < 3: return rnd.choice(['put ', 'put ', 'echo ', 'kind ']) + ' '.join(val(d - 1) for _ in range(rnd.randrange(1, 4)))
    if k == 3: return 'var ' + rnd.choice(NAMES) + ' ' + val(d)
    if k in (4, 5): return 'set ' + rnd.choice(NAMES) + ' ' + val(d)
    if k in (6, 7, 8): return op(d)
    if k == 9: return 'for ' + rnd.choice(NAMES + ['v']) + ' ' + rnd.choice([val(d - 1), '@l', '@(range 4)', '1 2 3']) + ' ' + blk(d - 1, '')
    if k == 10: return 'if ' + cond(d) + ' ' + blk(d - 1, '') + (' else ' + blk(d - 1, '') if rnd.random() < .5 else '')
    if k == 11: return 'var i 0; while $(( $i < 3 )) { set i $(( $i + 1 )); ' + cmd(d - 1) + ' }'
    if k == 12: return cmd(d - 1) + ' | ' + rnd.choice(['each v ' + blk(d - 1, ''), 'cat', 'tr a-z A-Z', 'head -1', 'sort', '$f', 'g', 'each v { put $v }'])
    if k == 13: return cmd(d - 1) + rnd.choice([' && ', ' || ']) + cmd(d - 1)
    if k == 14: return 'case ' + val(d - 1) + ' { ' + rnd.choice(['a', '*', "''", '[0-9]*', '$t']) + ' ' + blk(d - 1, '') + ' * ' + blk(d - 1, '') + ' }'
    if k == 15: return rnd.choice(['g', 'sq', 'two', 'mk', 'rec', '$f', '$x']) + ' ' + ' '.join(val(d - 1) for _ in range(rnd.randrange(3)))
    if k == 16: return 'var ' + rnd.choice(['f', 'g', 'h']) + ' ' + blk(d)
    if k == 17: return rnd.choice(['return', 'return ' + val(0), 'break', 'continue', 'exit 3', 'read x', 'wait', 'cd .', 'glob *', 'range ' + val(0)])
    if k == 18: return cmd(d - 1) + rnd.choice([' > o', ' >> o', ' 2> /dev/null', ' &> o', ' < o', ' 2>&1'])
    if k == 19: return blk(d - 1, '')
    if k == 20: return rnd.choice(['cat o', 'printf "%s\\n" ' + val(d - 1), 'seq 3', 'false', 'nosuch', 'yes | head -2', 'wc -c < o'])
    if k == 21: return 'trap ' + blk(d - 1, '')
    if k == 22: return 'var c ' + rnd.choice(['@(mk 1)', '$(mk 2)']) + '; $c[inc]; $c[inc]'
    return 'echo ' + val(d)


START = ["var x 5; var y 'a b'; var n 2; var t 'été x'; var l [3 [1 2] a]; var m [a: 1  k: [2 3]]; var f {|v| put $v }",
         'var g { put a b }; var sq {|x| put $(( $x * $x )) }; var two {|a b| put $b $a }; var h { echo h }',
         'var mk {|s| var c $s; put [inc: { set c $(( $c + 1 )); put $c }] }; var rec {|q| if $(( $q > 0 )) { rec $(( $q - 1 )) }; put $q }; echo o > o']


def session():
    """a session for the prompt: a value of each kind, then lines a grammar makes"""
    return '\n'.join(START + [cmd(3) for _ in range(rnd.randrange(4, 14))]) + '\n'


FAULT = re.compile(rb'segmentation fault|invalid memory|Stack error|stack overflow|Undefined word|bus error|illegal instruction'
                   rb'|floating|error -\d|dictionary full|control structure|^relf: |\nrelf: ')


def user():
    """an ordinary user's ids when started as root"""
    if os.getuid(): return None
    import pwd
    for n in ('claude', 'nobody'):
        try: p = pwd.getpwnam(n); return p.pw_uid, p.pw_gid
        except KeyError: pass
    return None


USER = user()


def limits():
    os.setsid()
    resource.setrlimit(resource.RLIMIT_CPU, (6, 7)); resource.setrlimit(resource.RLIMIT_FSIZE, (1 << 22, 1 << 22))
    resource.setrlimit(resource.RLIMIT_AS, (3 << 30, 3 << 30)); resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    if USER:
        resource.setrlimit(resource.RLIMIT_NPROC, (400, 400))
        os.setgid(USER[1]); os.setuid(USER[0])


BASE = tempfile.mkdtemp(prefix='cm-fuzz-'); os.chmod(BASE, 0o755)
BIN = BASE + '/bin'; os.mkdir(BIN)
for p in SAFE:
    f = shutil.which(p)
    if f: os.symlink(f, BIN + '/' + p)
ENV = {'PATH': BIN, 'HOME': '/', 'LC_ALL': 'C', 'RILL3_PATH': ROOT + '/lib', 'RILL_GC_STRESS': '',
       'RELF_JIT': '1'}   # there in every run: $env shows it
SCRIPT = BASE + '/s.cm'


def run(cmd, prompt=False, gc=False, t=8):
    d = BASE + '/w'; shutil.rmtree(d, ignore_errors=True); os.mkdir(d)
    if USER: os.chown(d, *USER)
    env = dict(ENV)
    if gc: env['RILL_GC_STRESS'] = '1'
    out = open(BASE + '/out', 'w+b')
    p = subprocess.Popen(cmd if prompt else cmd + [SCRIPT], stdin=open(SCRIPT) if prompt else subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT, cwd=d, env=env, preexec_fn=limits)
    try: st = p.wait(timeout=t)
    except subprocess.TimeoutExpired: st = None
    try: os.killpg(p.pid, signal.SIGKILL)
    except ProcessLookupError: pass
    if st is None: p.wait()
    out.seek(0); o = out.read(200000).replace(b'RILL_GC_STRESS: 1', b'RILL_GC_STRESS: ""').replace(b'RILL_GC_STRESS=1', b'RILL_GC_STRESS='); out.close()
    return st, o


STOPPED = (-signal.SIGXCPU, -signal.SIGXFSZ, -signal.SIGKILL)      # by the limits above, not by a fault


def bad(st, o):
    if st is None or st in STOPPED: return None
    if st < 0 or st == 70 or st > 128 + 64: return 'FAULT (status %s)' % st
    m = FAULT.search(o)
    return 'FAULT (%s)' % m.group().decode('latin-1').strip() if m else None


found = {}
slow = refused = 0
t0 = time.time()
try:
    for i in range(N):
        prompt = i % 2 == 1
        s = session().encode().decode('latin-1') if prompt else mutant()
        if UNSTABLE.search(s): continue
        with open(SCRIPT, 'w', encoding='latin-1') as f: f.write(s)
        os.chmod(SCRIPT, 0o644)
        res = []; why = None
        for n, c in ENGINES:
            st, o = run(c, prompt)
            if st is None or st in STOPPED: slow += 1; res = None; break
            why = bad(st, o)
            if why: why = '%s on %s' % (why, n); break
            res.append((st, o))
        if res and res[0][0] == 2 and res[0][1].startswith(b'cm: ') and res[0][1].count(b'\n') == 1: refused += 1    # as a rule, read and refused
        if not why and res and i % 4 < 2:                          # and with a collection at every safe point
            st, o = run(ENGINES[0][1], prompt, gc=True, t=20)
            if st is not None and st not in STOPPED:
                why = bad(st, o)
                why = why + ' under RILL_GC_STRESS' if why else None
                if not why and (st, o) != res[0]:                  # twice over (1012): `both | show`, two programs not
                    a = [run(ENGINES[0][1], prompt) for _ in range(3)]     # found, says so in the order they end
                    b = [run(ENGINES[0][1], prompt, gc=True, t=20) for _ in range(3)]
                    if all(x == a[0] for x in a) and all(x == b[0] for x in b) and a[0] != b[0]: why = 'DIFFER: RILL_GC_STRESS=1'
        if not why and res and any(r != res[0] for r in res[1:]) and b'too deep' not in b''.join(r[1] for r in res):
            again = [run(c, prompt) for _, c in ENGINES]
            if all(run(c, prompt) == a for (_, c), a in zip(ENGINES, again)) and any(r != again[0] for r in again[1:]):
                why = 'DIFFER: ' + ' / '.join(n for (n, _), r in zip(ENGINES[1:], again[1:]) if r != again[0])
        if why:
            k = why
            found.setdefault(k, []).append((i, s))
            if len(found[k]) <= 3:
                print('--- %s (mutant %d of seed %d)' % (why, i, SEED)); print(s[:700].encode('latin-1').decode('utf-8', 'replace').rstrip()); sys.stdout.flush()
            if KEEP:
                with open('%s/%s-%d-%d.cm' % (KEEP, re.sub(r'\W+', '-', why)[:40], SEED, i), 'w', encoding='latin-1') as f: f.write(s)
finally:
    shutil.rmtree(BASE, ignore_errors=True)
n = sum(len(v) for v in found.values())
print('cm-fuzz: %d mutants of %d scripts (seed %d), %s; %d refused at once, %d stopped as endless; %d findings of %d kinds, %.0f s'
      % (N, len(TEXTS), SEED, ' '.join(e for e, _ in ENGINES), refused, slow, n, len(found), time.time() - t0))
sys.exit(1 if n else 0)
