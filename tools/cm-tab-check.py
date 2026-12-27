#!/usr/bin/env python3
"""tools/cm-tab-check.py [IMAGE] - TAB at the command model's prompt, through a pseudo-terminal (911).

Keystroke sessions against bin/cm's prompt: a builtin's name completed (ech -> echo), a file whose
name holds a blank put in '...' (the language's quoting, not sh's backslashes), a function made at the prompt
completed by name, two TABs listing a directory, and a $name completed - in "..." too (914); a value's operations after it, by its kind (972) - :name (979). Each checks what the line ran or showed. Exits 1 if
any fails. tests/cm/run runs it.
"""
import multiprocessing, os, pty, select, shutil, sys, time, tempfile
img = sys.argv[1] if len(sys.argv) > 1 else 'kernel64-cm.img'
d = tempfile.mkdtemp(prefix='cm-tab-')
open(os.path.join(d, 'my notes.txt'), 'w').close()
open(os.path.join(d, 'other.txt'), 'w').close()
SPECIAL = ' "#$&\'()*;<>?@[\\]{|}'                    # what cm reads specially in a plain word
def fill(sub, names):   # a directory of its own, for a check's candidates
    os.mkdir(os.path.join(d, sub))
    for n in names: open(os.path.join(d, sub, n), 'w').close()
fill('sp', ['%02d%sz' % (i, c) for i, c in enumerate(SPECIAL)])
fill('co', ['alpha-one', 'alpha-two', 'alpha-three', 'beta', '.hidden'])
fill('dq', ['cost$5', 'back\\slash', 'plain'])
fill('many', ['f%03d' % i for i in range(130)])
os.mkdir(os.path.join(d, 'bin')); open(os.path.join(d, 'bin', 'zzprog'), 'w').write('#!/bin/sh\necho the program ran $1\n')
os.chmod(os.path.join(d, 'bin', 'zzprog'), 0o755); open(os.path.join(d, 'bin', 'zznot'), 'w').close()

def run(keys):
    pid, fd = pty.fork()
    if pid == 0:
        eng = os.environ.get('CM_ENGINE', './relf64')   # the engine the suite runs on (923)
        os.execv(eng, [eng, img])
    out = b''
    def drain(t):
        nonlocal out
        end = time.time() + t
        while time.time() < end:
            r, _, _ = select.select([fd], [], [], 0.05)
            if r:
                try: out += os.read(fd, 4096)
                except OSError: return
    drain(0.5)
    for k in keys:
        os.write(fd, k.encode()); drain(0.4)
    os.write(fd, b'exit\r')
    for _ in range(40):                                  # gone, or - a quote left open - killed (1008)
        drain(0.05)
        if os.waitpid(pid, os.WNOHANG)[0]: return out.decode('utf-8', 'replace')
    out += b'<killed>'
    try: os.kill(pid, 9); os.waitpid(pid, 0)
    except ChildProcessError: pass
    return out.decode('utf-8', 'replace')

checks = [
    ('a builtin completed', ['ech\t', 'tab-completed\r'], '\r\ntab-completed\r\n'),
    ("a name with a blank put in '...'", ['echo %s/my\t' % d, '\r'], "\r\n%s/my notes.txt\r\n" % d),   # echo: GNU ls quotes at a terminal (925)
    ('a function completed', ['var greetings { echo hey from a function }\r', 'gree\t', '\r'], '\r\nhey from a function\r\n'),
    ('two TABs list', ['ls %s/\t\t' % d, '\x03'], 'my notes.txt  other.txt'),
    ('a $name completed', ['var greeting hello\r', 'echo $gree\t', '\r'], '\r\nhello\r\n'),
    ('a $name in quotes', ['var greeting hi\r', 'echo "say $gree\t!"\r'], '\r\nsay hi!\r\n'),
    # a value's operations after it (972): its kind's, by the variable's value at the prompt - a word begun with : (979)
    ("a list's operation", ['var l [3 1 2]\r', 'echo $($l :cou\t)\r'], '\r\n3\r\n'),
    ("a map's operations listed", ['var m [a: 1]\r', '$m \t\t', '\x03'], ':count  :del  :get  :has  :keys  :merge  :set  :with'),  # set, del (976), with (980)
    ("a text's operation", ['var t hello\r', 'echo $($t :up\t)\r'], '\r\nHELLO\r\n'),
    ("a quoted text's", ["echo $('a,b' :spl\t , | wc -l)\r"], '\r\n2\r\n'),
    ("$env's, a map's", ['echo $(( $($env :cou\t) > 0 ))\r'], '\r\ntrue\r\n'),
    ("a text's next word a file's, not an operation's", ['var e echo\r', '$e %s/oth\t\r' % d], '\r\n%s/other.txt\r\n' % d),
    ("a block's none: its files", ['var b {|f| echo got $f }\r', '$b %s/oth\t\r' % d], '\r\ngot %s/other.txt\r\n' % d),
    # 1008: what mutants of the completion had survived
    ('what all share, inserted; then their list, sorted', ['echo %s/co/a\t' % d, '\t', '\x03'], 'alpha-one  alpha-three  alpha-two'),
    ('... as far as it goes', ['echo %s/co/a\tt\t\r' % d], '/co/alpha-t\r\n'),
    ('no dot-file unless asked for', ['ls %s/co/\t' % d, '\x03'], 'alpha-one  alpha-three  alpha-two  beta  \r\n'),
    ('a dot-file asked for', ['echo %s/co/.\t\r' % d], '/co/.hidden\r\n'),
    ('in "...", a $ escaped', ['echo "%s/dq/c\t\r' % d], '/dq/cost$5\r\n'),
    ('in "...", a \\ escaped', ['echo "%s/dq/b\t\r' % d], '/dq/back\\slash\r\n'),
    ('an escape read back in "..."', ['echo "%s/dq/cost\\$\t\r' % d], '/dq/cost$5\r\n'),
    ("a $ in '...' names no variable", ['var cost 1\r', "echo '%s/dq/cost$\t\r" % d], '/dq/cost$5\r\n'),
    ("a directory goes on", ['echo %s/d\tp\t\r' % d], '/dq/plain\r\n'),
    ('130 counted, not listed', ['ls %s/many/f\t' % d, '\t', '\x03'], 'about 130 candidates'),
    ('a program on PATH', ['$env :set PATH "%s/bin:/usr/bin:/bin"\r' % d, 'zz\targ\r'], '\r\nthe program ran arg\r\n'),
    ('... after a pipe', ['$env :set PATH "%s/bin:/usr/bin:/bin"\r' % d, 'echo a | zz\tpiped\r'], '\r\nthe program ran piped\r\n'),
    ('... in a block, after if', ['$env :set PATH "%s/bin:/usr/bin:/bin"\r' % d, 'if true { zz\tin }\r'], '\r\nthe program ran in\r\n'),
    ('nothing to complete: the bell', ['echo %s/nosuch\t' % d, '\x03'], '\x07'),
    ("the word after a ; a command", ['echo a; ech\tb\r'], '\r\na\r\nb\r\n'),
] + [('a %r in a name' % c, ['echo %s/sp/%02d\t\r' % (d, i)], '/sp/%02d%sz\r\n' % (i, c)) for i, c in enumerate(SPECIAL) if c != "'"]
bad = 0
with multiprocessing.get_context('fork').Pool(6) as pool: outs = pool.map(run, [keys for _, keys, _ in checks])   # they wait, mostly; fork, not Python 3.14's fork server, which runs this file again (1014)
for (name, keys, want), out in zip(checks, outs):
    ok = want in out
    bad += not ok
    print('%s %s' % ('ok  ' if ok else 'FAIL', name))
# a script's line at a terminal is seen when it is made, not when the script ends (1013): this one goes on for ever
with open(d + '/slow.cm', 'w') as f: f.write('echo first; var n 0; while true { set n $(( $n + 1 )) }\n')
pid, fd = pty.fork()
if pid == 0: os.execv(os.environ.get('CM_ENGINE', './relf64'), ['cm', img, d + '/slow.cm'])
seen = select.select([fd], [], [], 10)[0] and b'first' in os.read(fd, 100)
os.kill(pid, 9); os.waitpid(pid, 0)
bad += not seen
print('%s a line of a script that goes on' % ('ok  ' if seen else 'FAIL'))
shutil.rmtree(d)
print('cm-tab-check: %d of %d failed' % (bad, len(checks) + 1))
sys.exit(1 if bad else 0)
