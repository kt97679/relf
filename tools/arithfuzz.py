#!/usr/bin/env python3
"""Differential fuzzing of $((...)): random expressions, a third of them
damaged, in this shell, dash, bash, yash and mksh (Iteration 1008).

  python3 tools/arithfuzz.py [N] [SEED] [SHELL]

Each expression runs in a subshell of one script, with variables that hold
numbers in several forms - octal, hexadecimal, signed, padded, empty,
unset - and assignments, whose effect is printed too. A finding is an
expression where dash and bash agree - on a value, or that it is an
error - and this shell does not, or where the two differ and this shell
agrees with neither; for that second kind yash and mksh are shown too.
Before 1008 this shell took `$((1 +))` for 1 and `$((a b))` for a, and
nothing here had ever asked it.
"""
import os
import random
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
N = int(sys.argv[1]) if len(sys.argv) > 1 else 2000
SEED = int(sys.argv[2]) if len(sys.argv) > 2 else 1008
SHELL = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else os.path.join(ROOT, 'relfsh')
rng = random.Random(SEED)
BINARY = '+ - * / % << >> < <= > >= == != & ^ | && ||'.split()
ASSIGN = '= += -= *= /= %= <<= >>= &= ^= |='.split()
NUMBERS = '0 1 2 7 42 010 0x1F 0XfF 07 100 9223372036854775807 4294967296 3 5'.split()
SETUP = "a=5 b=-3 c=010 d=0x1f e= f='+7' g=' 12 ' h=0\n"


def sp():
    return rng.choice(['', '', ' '])


def expr(d):
    k = rng.randrange(14)
    if d <= 0 or k < 3:
        return rng.choice(NUMBERS) if rng.random() < .5 else rng.choice('a b c d e f g h unset'.split())
    if k < 9:
        return expr(d - 1) + sp() + rng.choice(BINARY) + sp() + expr(d - 1)
    if k == 9:
        return '(' + sp() + expr(d - 1) + sp() + ')'
    if k == 10:
        return rng.choice(['- ', '+ ', '! ', '~', '!', '-']) + expr(d - 1)
    if k == 11:
        return expr(d - 1) + sp() + '?' + sp() + expr(d - 1) + sp() + ':' + sp() + expr(d - 1)
    if k == 12:
        return '(' + rng.choice('abcd') + sp() + rng.choice(ASSIGN) + sp() + expr(d - 1) + ')'
    return '$' + rng.choice('abcd')


def damage(e):
    t = list(e)
    for _ in range(rng.choice((1, 1, 2))):
        i = rng.randrange(len(t) + 1)
        if rng.randrange(3) == 0 and t:
            del t[min(i, len(t) - 1)]
        else:
            t.insert(i, rng.choice('0189ax+-*/%<>=!&|^~()?: .$@#[],'))
    return ''.join(t)


def usable(e):
    """No other expansion got in, and the parentheses still pair."""
    if any(x in e for x in ('$(', '$$', '$?', '$#', '$!', '$-', '$@', '$*')):
        return False
    depth = 0
    for ch in e:
        depth += (ch == '(') - (ch == ')')
        if depth < 0:
            return False
    return depth == 0


def main():
    exprs = []
    while len(exprs) < N:
        e = expr(3)
        if rng.random() < .35:
            e = damage(e)
        if usable(e):
            exprs.append(e)
    fd, script = tempfile.mkstemp(prefix='arithfuzz-', suffix='.sh')
    with os.fdopen(fd, 'w') as f:
        f.write(SETUP)
        for i, e in enumerate(exprs):
            f.write('(echo "%d:$((%s)) $a $b $c $d") 2>/dev/null || echo %d:error\n' % (i, e, i))

    def run(cmd):
        try:
            out = subprocess.run(cmd + [script], capture_output=True, stdin=subprocess.DEVNULL, timeout=600).stdout
        except FileNotFoundError:
            return {}
        lines = (l.partition(':') for l in out.decode('latin-1').split('\n'))
        return {int(i): v for i, _, v in lines if i.isdigit()}

    ours, dash, bash, yash, mksh = map(run, ([SHELL], ['dash'], ['bash', '--posix'], ['yash'], ['mksh']))
    os.unlink(script)
    findings = 0
    for i, e in enumerate(exprs):
        x, y, z = ours.get(i), dash.get(i), bash.get(i)
        if x == y or x == z and y != z:
            continue
        findings += 1
        print('%r: %s; dash %s, bash %s, yash %s, mksh %s' % (e, x, y, z, yash.get(i), mksh.get(i)))
    print('arithfuzz: %d expressions, seed %d; dash and bash agree on %d; %d finding(s)' % (
        N, SEED, sum(dash.get(i) == bash.get(i) for i in range(N)), findings))
    return findings != 0


sys.exit(main())
