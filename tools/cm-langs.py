#!/usr/bin/env python3
"""tools/cm-langs.py [ROUNDS] - rill3 beside Python on eight small programs (Iteration 1010).

tools/cm-bench.py measures rill3 against itself, on loops of arithmetic and calls. This asks what a script does: lines
read, words counted in a map, records, lists that grow, texts made and printed. Each program is written the plain way in
both languages, must print the same in both, and runs on the C engine and as native code (./rill3-native): CPU time of
the whole run, starting and compiling included, the best of ROUNDS (3). CM_ENGINE=relf32 runs it on
4-byte cells, as a 32-bit machine does by itself. What it found first: a line read a byte at a
time, 1.29 s for 100,000 where Python takes 0.03; a text's characters counted a byte at a time; a stage's input
written to its file in two calls a line.
"""
import os, random, resource, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROUNDS = int(sys.argv[1]) if len(sys.argv) > 1 else 3

PROGRAMS = {   # name: (rill3, Python)
'a call in a call': (r'''
var fib {|n| if $(( $n < 2 )) { put $n } else { put $(( $(fib $(( $n - 1 ))) + $(fib $(( $n - 2 ))) )) } }
echo $(fib 24)
''', r'''
def fib(n): return n if n < 2 else fib(n - 1) + fib(n - 2)
print(fib(24))
'''),
'lines read': (r'''
var n 0
each line { if $line :has 99 { set n $(( $n + 1 )) } } < lines.txt
echo $n
''', r'''
n = 0
for line in open('lines.txt'):
    if '99' in line: n += 1
print(n)
'''),
'words counted': (r'''
var m [:]
each line { for w @($line :split " ") { $m :set $w $(( $($m :get $w 0) + 1 )) } } < words.txt
echo $($m :count) $m[w17]
''', r'''
m = {}
for line in open('words.txt'):
    for w in line.rstrip('\n').split(' '): m[w] = m.get(w, 0) + 1
print(len(m), m['w17'])
'''),
'a list grown': (r'''
var l []
for i @(range 200000) { $l :append $(( $i * 7 % 1000 )) }
var t 0
for x @l { set t $(( $t + $x )) }
echo $($l :count) $t
''', r'''
l = []
for i in range(200000): l.append(i * 7 % 1000)
t = 0
for x in l: t += x
print(len(l), t)
'''),
'primes sieved': (r'''
var n 100000
var s [@(range $n | each i { put 1 })]
var c 0; var i 2
while $(( $i < $n )) {
    if $(( $s[$i] == 1 )) {
        set c $(( $c + 1 ))
        var j $(( $i * 2 ))
        while $(( $j < $n )) { $s :set $j 0; set j $(( $j + $i )) }
    }
    set i $(( $i + 1 ))
}
echo $c
''', r'''
n = 100000
s = [1 for i in range(n)]
c = 0; i = 2
while i < n:
    if s[i] == 1:
        c += 1
        j = i * 2
        while j < n: s[j] = 0; j += i
    i += 1
print(c)
'''),
'records': (r'''
var rs []
for i @(range 20000) { $rs :append [id: $i  name: "n$i"  v: $(( $i * 31 % 977 ))] }
var best [:]
for r @rs {
    var k $(( $r[v] % 100 ))
    if $best :has $k { if $(( $r[v] > $best[$k][v] )) { $best :set $k $r } } else { $best :set $k $r }
}
var t 0
for k @($best :keys) { set t $(( $t + $best[$k][v] )) }
echo $t $($best :count)
''', r'''
rs = []
for i in range(20000): rs.append(dict(id=i, name=f'n{i}', v=i * 31 % 977))
best = {}
for r in rs:
    k = r['v'] % 100
    if k in best:
        if r['v'] > best[k]['v']: best[k] = r
    else: best[k] = r
print(sum(best[k]['v'] for k in best), len(best))
'''),
'a text grown': (r'''
var t ""; var i 0
while $(( $i < 20000 )) { set t "$t$i,"; if $(( $($t :count) > 5000 )) { set t "" }; set i $(( $i + 1 )) }
echo $t
''', r'''
t = ''; i = 0
while i < 20000:
    t = f'{t}{i},'
    if len(t) > 5000: t = ''
    i += 1
print(t)
'''),
'lines printed': (r'''
for i @(range 50000) { echo "item $i: $(( $i * 3 )) and $(( $i % 7 ))" }
''', r'''
for i in range(50000): print(f'item {i}: {i * 3} and {i % 7}')
'''),
}

def run(argv):
    best = 1e9
    for _ in range(ROUNDS):
        a = resource.getrusage(resource.RUSAGE_CHILDREN)
        r = subprocess.run(argv, capture_output=True)
        b = resource.getrusage(resource.RUSAGE_CHILDREN)
        best = min(best, b.ru_utime + b.ru_stime - a.ru_utime - a.ru_stime)
    return best, r.stdout + r.stderr

eng = os.environ.get('CM_ENGINE') or ('relf64' if os.path.exists(os.path.join(ROOT, 'relf64')) else 'relf32')   # 32: 1012
engines = [[os.path.join(ROOT, eng), os.path.join(ROOT, 'kernel%s-cm.img' % ('32' if '32' in os.path.basename(eng) else '64'))]]
native = os.path.join(ROOT, 'rill3-native')
if os.path.exists(native) and '32' not in os.path.basename(eng): engines.append([native])
bad = 0
with tempfile.TemporaryDirectory(prefix='relf-langs-') as d:
    os.chdir(d)
    r = random.Random(5)
    with open('words.txt', 'w') as f:
        for _ in range(20000): f.write(' '.join('w%d' % r.randrange(5000) for _ in range(10)) + '\n')
    with open('lines.txt', 'w') as f:
        for i in range(100000): f.write('line number %d of the file\n' % i)
    print('%-18s %8s %9s %8s   seconds' % ('', 'Python', 'bytecode', 'native' if len(engines) > 1 else ''))
    for name, (rill, py) in PROGRAMS.items():
        open('p.cm', 'w').write(rill.lstrip()); open('p.py', 'w').write(py)
        t, want = run([sys.executable, 'p.py'])
        row = [t]
        for e in engines:
            t, got = run(e + ['p.cm'])
            row.append(t)
            if got != want: bad += 1; print('%s: %s printed %r, Python %r' % (name, e[0], got[:80], want[:80]))
        print('%-18s' % name, '%8.3f' % row[0], ' '.join('%8.3f' % t for t in row[1:]))
sys.exit(bad > 0)
