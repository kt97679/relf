#!/usr/bin/env python3
"""tools/metamorph.py [SHELL] [REF] - metamorphic testing of the shell.

Every script of the differential suite (tests/diff/cases) is run as it
is, and rewritten in ways that should not change what it prints: its
body in braces, a subshell, eval, `if :; then`, a function, a case arm,
a loop run once, sourced with `.`, piped through cat, twice in a loop and
in a function beside twice written out; and, since 1009, in its spelling: a backslash and a newline put between any two characters
where they count for nothing (XCU 2.2.1), tabs beside its blanks. The shell is
compared with ITSELF - no expected output. TESTING-IDEAS.md 1; written
in Iteration 557.

A rewriting is not neutral for every script: `exit` inside ( ) ends only
the subshell, $LINENO moves, `break` finds the loop. So a difference is
counted against the shell only when the reference shell (dash by
default) shows no difference between the same two scripts; otherwise the
rewriting was not neutral, and it is tallied as such, not as a finding.
Not for a new spelling: dash itself loses a continuation in `$\\
(` and
some more, so that it stays the same is asked of this shell alone.
A script whose output differs between two plain runs is set aside.
Stdout and the exit status are compared; stderr is not (line numbers).
"""
import os, random, re, subprocess, sys, tempfile, shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SH = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(ROOT, 'relfsh')
REF = sys.argv[2] if len(sys.argv) > 2 else shutil.which('dash')
CASES = os.path.join(ROOT, 'tests', 'diff', 'cases')

def q(s):                     # single-quote s for eval
    return "'" + s.replace("'", "'\\''") + "'"

class Lost(Exception): pass      # a script this reader of ours cannot follow

def spelling(s):
    """Where a continuation may stand - before s[i] - and which of its blanks may have a tab beside them."""
    joins, blanks, docs = [], [], []
    def text(i, end, tabs):      # commands, a word's braces, an expression, a quoted part: up to end
        start = True             # at a word's first character: a # is a comment
        while i < len(s):
            c = s[i]
            if end and s.startswith(end, i): return i + len(end)
            if c == '\\': i += 2; start = False; continue
            if c == '\n' and docs and tabs:
                i += 1
                for tag, quoted, dash in docs:       # the bodies: none of our business
                    goes_on = False              # a line that ends in a backslash: the next is no delimiter
                    while True:
                        j = s.find('\n', i); j = len(s) if j < 0 else j
                        line = s[i:j]; i = j + 1
                        if not goes_on and (line.lstrip('\t') if dash else line) == tag: break
                        goes_on = not quoted and (len(line) - len(line.rstrip('\\'))) % 2 == 1
                        if i >= len(s): raise Lost
                docs.clear(); start = True; continue
            if tabs and c == '#' and start:
                j = s.find('\n', i)
                if j < 0: return len(s)
                i = j; continue
            joins.append(i)
            if tabs and c in ' \t': blanks.append(i)
            start = tabs and c in ' \t\n;&|()'
            if tabs and s.startswith('<<', i):
                m = re.compile(r"<<(-?)[ \t]*(\\?)(['\"]?)([A-Za-z_]+)\3").match(s, i)
                if not m: raise Lost
                docs.append((m.group(4), bool(m.group(2) or m.group(3)), m.group(1))); i = m.end(); continue
            if c == "'" and end != '"':
                j = s.find("'", i + 1)
                if j < 0: raise Lost
                i = j + 1; continue
            if c == '`':
                j = i + 1
                while j < len(s) and s[j] != '`': j += 2 if s[j] == '\\' else 1
                i = j + 1; continue
            if s.startswith("$'", i) and end != '"': raise Lost
            if c == '"' : i = text(i + 1, '"', False); continue
            if s.startswith('$((', i): i = text(i + 3, '))', False); continue
            if s.startswith('$(', i):
                j = text(i + 2, ')', True)
                if re.search(r'\bcase\b|\(', s[i + 2:j - 1]) or docs: raise Lost
                i = j; continue
            if s.startswith('${', i): i = text(i + 2, '}', False); continue
            i += 1
        if end: raise Lost
        return i
    text(0, '', True)
    return joins, blanks

def spelled(s, seed, share):
    rng = random.Random(seed)
    joins, blanks = spelling(s)
    out, at = [], set(j for j in joins if rng.random() < share)
    tab = set(b for b in blanks if rng.random() < 0.5)
    for i, c in enumerate(s):
        if i in at: out.append('\\\n')
        if i in tab: out.append(rng.choice(['\t', ' \t ', '  ']))
        out.append(c)
    return ''.join(out)

REWRITES = [
    ('braces',   lambda s, f: '{\n%s\n}\n' % s, True),
    ('subshell', lambda s, f: '(\n%s\n)\n' % s, True),
    ('eval',     lambda s, f: 'eval %s\n' % q(s), True),
    ('if-true',  lambda s, f: 'if :; then\n%s\nfi\n' % s, True),
    ('function', lambda s, f: '__mm() {\n%s\n}\n__mm "$@"\n' % s, True),
    ('case-arm', lambda s, f: 'case x in\nx)\n%s\n;;\nesac\n' % s, True),
    ('loop-once', lambda s, f: 'for __mm in 1; do\n%s\ndone\n' % s, True),
    ('dot',      lambda s, f: '. %s\n' % f, True),
    ('pipe-cat', lambda s, f: '{\n%s\n} | cat\n' % s, False),   # the status is cat's
    ('twice',    lambda s, f: 'for __mm in 1 2; do\n%s\ndone\n' % s, True, lambda s: '%s\n:\n%s\n:\n' % (s, s)),
    ('called-twice', lambda s, f: '__mm() {\n%s\n}\n__mm "$@"\n:\n__mm "$@"\n:\n' % s, True, lambda s: '%s\n:\n%s\n:\n' % (s, s)),
    ('joined-a', lambda s, f: spelled(s, 1, 0.05), True),        # these the reference has no say in
    ('joined-b', lambda s, f: spelled(s, 2, 0.3), True),
    ('joined-c', lambda s, f: spelled(s, 3, 1.0), True),
]

def run(shell, text, work):
    path = os.path.join(work, 'script.sh')
    open(path, 'w').write(text)
    try:
        r = subprocess.run([shell, path], cwd=work, stdin=subprocess.DEVNULL, capture_output=True, timeout=10)
        return r.stdout, r.returncode
    except subprocess.TimeoutExpired:
        return b'<timeout>', -1

findings, neutral_fail, tried, unstable, lineno, lost = [], {}, 0, 0, 0, 0
names = sorted(f for f in os.listdir(CASES) if f.endswith('.sh'))
for name in names:
    src = open(os.path.join(CASES, name)).read()
    if 'LINENO' in src:
        # every rewriting adds lines above the code, so $LINENO moves with
        # it - rightly; the reference cannot vouch for it either, since
        # dash counts from a function's start (the first run's only
        # "findings", all seven in lineno-475.sh)
        lineno += 1
        continue
    with tempfile.TemporaryDirectory() as work:
        orig = os.path.join(work, 'orig.sh')
        open(orig, 'w').write(src)
        base = run(SH, src, work)
        if run(SH, src, work) != base:
            unstable += 1
            continue
        rbase = run(REF, src, work) if REF else None
        once, ronce = base, rbase
        for label, rw, keep_status, *other in REWRITES:
            # `twice`: a text run again must do what the same text read again does (1011: `export A=1` in a function
            # did it once, the word split for good) - so what it is compared with is the script written out twice
            base, rbase = (run(SH, other[0](src), work), run(REF, other[0](src), work) if REF else None) if other else (once, ronce)
            try: text = rw(src, orig)
            except Lost: lost += 1; continue
            got = run(SH, text, work)
            tried += 1
            same = got[0] == base[0] and (got[1] == base[1] or not keep_status)
            if same:
                continue
            if REF and not label.startswith('joined'):   # neutral for the reference?
                rgot = run(REF, text, work)
                rsame = rgot[0] == rbase[0] and (rgot[1] == rbase[1] or not keep_status)
                if not rsame:
                    neutral_fail[label] = neutral_fail.get(label, 0) + 1
                    continue
            findings.append((name, label, base, got))

print('%d scripts (%d set aside as unstable, %d for reading $LINENO), %d rewritings run; reference: %s'
      % (len(names), unstable, lineno, tried, REF or 'none'))
if lost: print('new spellings not made, the script too much for their reader: %d' % lost)
print('not neutral for the reference either (not findings): %s'
      % (', '.join('%s %d' % kv for kv in sorted(neutral_fail.items())) or 'none'))
print('findings - the shell changed its output, the reference did not: %d' % len(findings))
for name, label, (o1, s1), (o2, s2) in findings[:12]:
    a = o1.decode(errors='replace').strip().splitlines(); b = o2.decode(errors='replace').strip().splitlines()
    first = next((i for i in range(max(len(a), len(b))) if (a[i:i+1] or [None]) != (b[i:i+1] or [None])), 0)
    print('  %-34s %-9s status %s -> %s; line %d: %r -> %r'
          % (name, label, s1, s2, first + 1, (a[first:first+1] or [''])[0][:40], (b[first:first+1] or [''])[0][:40]))
