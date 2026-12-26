#!/usr/bin/env python3
"""What grows faster than its input (Iteration 1008).

  python3 tools/scaling.py [--cm] [SHELL...]

Each case is a script made for a size n. It runs at n and at 8 n, and the
time of the second over the first says how it grows: about 8 is a line,
64 a square. A case is reported when its larger run takes 50 ms or more
and more than 20 times the smaller one's - unless dash's grows as fast,
the work being a square whoever does it (x=${x#?} copies the rest each
time). With no SHELL: ./relfsh64. --cm: the cases of rill3's language,
./relf64 kernel64-cm.img. The first thing it found: `echo *` in a
directory of 6,000 files took a second, the names sorted by insertion.
"""
import os
import resource
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def lines(n, f):
    return '\n'.join(f(i) for i in range(n)) + '\n'


SH = {
    'glob, n files': (1000, lambda n: 'cd files%d; set -- *; echo $#' % n),
    'glob of two levels': (1000, lambda n: 'echo files%d/../files%d/* | wc -c' % (n, n)),
    'n words split': (4000, lambda n: "x=$(seq %d); set -- $x; echo $#" % n),
    'n words split by a colon': (4000, lambda n: "x=$(seq %d | tr '\\n' :); IFS=:; set -- $x; echo $#" % n),
    'for over n words': (4000, lambda n: 'for i in $(seq %d); do :; done' % n),
    'for over n words written': (4000, lambda n: 'for i in %s; do :; done' % ' '.join(map(str, range(n)))),
    'n arguments shifted': (4000, lambda n: 'set -- $(seq %d); while [ $# -gt 0 ]; do shift; done' % n),
    '"$@" of n': (4000, lambda n: 'set -- $(seq %d); for i in "$@"; do :; done; set -- "$@" "$@"; echo $#' % n),
    '"$*" of n': (4000, lambda n: 'set -- $(seq %d); x="$*"; echo ${#x}' % n),
    'echo n words': (4000, lambda n: 'echo $(seq %d) | wc -c' % n),
    'printf n words': (4000, lambda n: "printf '%%s\\n' $(seq %d) | wc -l" % n),
    'n variables set': (2000, lambda n: lines(n, lambda i: 'v%d=%d' % (i, i)) + 'echo $v1'),
    'n variables read': (2000, lambda n: lines(n, lambda i: 'v%d=%d' % (i, i)) + lines(n, lambda i: ': $v%d' % i)),
    'n variables listed': (1000, lambda n: lines(n, lambda i: 'v%d=%d' % (i * 7919 % 100003, i)) + 'set | wc -l'),
    'n variables exported': (1000, lambda n: lines(n, lambda i: 'export v%d=%d' % (i, i)) + 'export -p | wc -l'),
    'n variables unset': (1000, lambda n: lines(n, lambda i: 'v%d=%d' % (i, i)) + lines(n, lambda i: 'unset v%d' % i)),
    'n functions': (1000, lambda n: lines(n, lambda i: 'f%d() { :; }' % i) + lines(n, lambda i: 'f%d' % i)),
    'n functions unset': (1000, lambda n: lines(n, lambda i: 'f%d() { :; }' % i) + lines(n, lambda i: 'unset -f f%d' % i)),
    'one function redefined': (2000, lambda n: lines(n, lambda i: 'f() { :; }') + 'f'),
    'n aliases': (1000, lambda n: lines(n, lambda i: 'alias a%d=:' % i) + lines(n, lambda i: 'a%d' % i)),
    'n lines of script': (4000, lambda n: lines(n, lambda i: 'echo $((%d + 1)) > /dev/null' % i)),
    'n commands on a line': (4000, lambda n: '; '.join(': %d' % i for i in range(n)) + '\n'),
    'n && in a row': (4000, lambda n: ' && '.join(': %d' % i for i in range(n)) + '\n'),
    'a block of n lines': (4000, lambda n: '{\n' + lines(n, lambda i: ': %d' % i) + '}\n'),
    'a case of n items': (2000, lambda n: 'x=none\ncase $x in\n' + lines(n, lambda i: 'a%d) echo %d;;' % (i, i)) + 'esac\n'),
    'n nested groups': (100, lambda n: '{ ' * n + ':' + '; }' * n),
    'n nested ifs': (100, lambda n: 'if :; then ' * n + ':' + '; fi' * n),
    'n nested $( )': (20, lambda n: 'echo $(' * n + 'echo a' + ')' * n),
    'a here-document of n lines': (4000, lambda n: 'cat <<E | wc -l\n' + lines(n, lambda i: 'line $((1)) %d' % i) + 'E\n'),
    'n here-documents': (500, lambda n: lines(n, lambda i: 'read x <<E\n%d\nE' % i)),
    'a quoted text of n lines': (4000, lambda n: "x='" + lines(n, lambda i: 'line %d' % i) + "'; echo ${#x}"),
    'n lines captured': (8000, lambda n: 'x=$(seq %d); echo ${#x}' % n),
    'n lines read': (4000, lambda n: 'seq %d | while read x; do :; done' % n),
    'n lines read from a file': (4000, lambda n: 'seq %d > seq.txt; while read x; do :; done < seq.txt' % n),
    'a line of n bytes read': (20000, lambda n: 'printf %%0%dd 1 | { read x; echo ${#x}; }' % n),
    'a text grown n times': (4000, lambda n: 'x=; i=0; while [ $i -lt %d ]; do x=$x.; i=$((i+1)); done; echo ${#x}' % n),
    'a text cut n times': (2000, lambda n: 'x=$(printf %%0%dd 1); while [ "$x" ]; do x=${x#?}; done' % n),
    '${x#*c} of n bytes': (20000, lambda n: 'x=$(printf %%0%dd 1); echo ${#x} "${x#*1}" "${x%%%%1*}" | wc -c' % n),
    '${x##*[c]} of n bytes': (2000, lambda n: 'x=$(printf %%0%dd 1); echo "${x##*[1]}" "${x%%%%[1]*}" | wc -c' % n),
    'case of a text of n bytes': (20000, lambda n: 'x=$(printf %%0%dd 1); case $x in *1) echo y;; esac' % n),
    'an expression of n terms': (2000, lambda n: 'echo $((%s))' % '+'.join(['1'] * n)),
    'a word of n pieces': (4000, lambda n: 'a=x; x=%s; echo ${#x}' % ('"$a"b' * n)),
    'n escapes': (4000, lambda n: 'x=%s; echo ${#x}' % ('\\a' * n)),
    'recursion n deep': (100, lambda n: 'f() { [ $1 -gt 0 ] && f $(($1 - 1)); :; }; f %d' % n),
    'local, n deep': (100, lambda n: 'f() { local a=$1; [ $1 -gt 0 ] && f $(($1 - 1)); :; }; f %d' % n),
    'n jobs': (50, lambda n: lines(n, lambda i: ': &') + 'wait'),
    'n commands run': (50, lambda n: lines(n, lambda i: '/bin/true')),
    'n subshells': (100, lambda n: lines(n, lambda i: '( : )')),
    'n files sourced': (500, lambda n: 'echo : > s.sh\n' + lines(n, lambda i: '. ./s.sh')),
    'eval of n lines': (4000, lambda n: "eval '" + lines(n, lambda i: ': %d' % i) + "'"),
    'getopts over n options': (2000, lambda n: 'set -- %s; while getopts a o; do :; done; echo $OPTIND' % ('-a ' * n)),
    'getopts over n letters': (2000, lambda n: 'set -- -%s; while getopts a o; do :; done; echo $OPTIND' % ('a' * n)),
    'an assignment before n commands': (2000, lambda n: lines(n, lambda i: 'x=%d :' % i)),
    'set -- of n, n times': (400, lambda n: 'set -- $(seq %d); for i in "$@"; do set -- "$@"; done; echo $#' % n),
}

CM = {
    'glob, n files': (1000, lambda n: 'for f @(glob "files%d/*") { }' % n),
    'for over n numbers': (8000, lambda n: 'for i @(range %d) { }' % n),
    'a list of n, appended': (8000, lambda n: 'var l []; for i @(range %d) { $l :append $i }; echo $($l :count)' % n),
    'a list of n, indexed': (4000, lambda n: 'var l [@(range %d)]; var s 0; for i @(range %d) { set s $(( $s + $l[$i] )) }; echo $s' % (n, n)),
    'a map of n': (4000, lambda n: 'var m [:]; for i @(range %d) { $m :set "k$i" $i }; echo $($m :count)' % n),
    'a map of n, looked up': (4000, lambda n: '''var m [:]; for i @(range %d) { $m :set "k$i" $i }; for i @(range %d) { if $m :has "k$i" { } }''' % (n, n)),
    'a map of n, emptied': (2000, lambda n: '''var m [:]; for i @(range %d) { $m :set "k$i" $i }; for i @(range %d) { $m :del "k$i" }; echo $($m :count)''' % (n, n)),
    'the first of a list deleted, n times': (2000, lambda n: 'var l [@(range %d)]; while $(( $($l :count) > 0 )) { $l :del 0 }' % n),
    'a text grown n times': (4000, lambda n: 'var t ""; for i @(range %d) { set t "$t." }; echo $($t :count)' % n),
    'n lines captured': (8000, lambda n: 'var t $(seq %d); echo $($t :count)' % n),
    'n lines read': (4000, lambda n: 'var x ""; seq %d > seq.txt; while read x { } < seq.txt' % n),
    'a text split': (8000, lambda n: 'var t $(seq %d); var l [@($t :split "\\n")]; echo $($l :count)' % n),
    'a list joined': (8000, lambda n: 'var l [@(range %d)]; var t $($l :join ,); echo $($t :count)' % n),
    'a text sliced n times': (2000, lambda n: 'var t $(seq %d); for i @(range %d) { var c $($t :slice $i $(( $i + 1 ))) }' % (n, n)),
    'two lists compared': (8000, lambda n: 'var a [@(range %d)]; var b [@(range %d)]; echo $(( $a == $b ))' % (n, n)),
    'n lines of script': (4000, lambda n: lines(n, lambda i: 'echo %d' % i)),
    'n variables': (500, lambda n: lines(n, lambda i: 'var v%d %d' % (i, i))),
    'n commands on a line': (4000, lambda n: '; '.join('echo %d' % i for i in range(n)) + '\n'),
    'n && in a row': (100, lambda n: ' && '.join('echo %d' % i for i in range(n)) + '\n'),
    'n elifs': (100, lambda n: 'if false { }' + ' elif false { }' * n + '\n'),
    'a block of n lines': (2000, lambda n: 'if true {\n' + lines(n, lambda i: 'echo %d' % i) + '}\n'),
    'n functions': (500, lambda n: lines(n, lambda i: 'var f%d { }' % i) + lines(n, lambda i: 'f%d' % i)),
    'a case of n arms': (1000, lambda n: 'case none {\n' + lines(n, lambda i: 'a%d { echo %d }' % (i, i)) + '}\n'),
    'a list of n written': (4000, lambda n: 'var l [%s]; echo $($l :count)' % ' '.join(map(str, range(n)))),
    'a map of n written': (2000, lambda n: 'var m [%s]; echo $($m :count)' % ' '.join('k%d: %d' % (i, i) for i in range(n))),
    'n nested blocks': (20, lambda n: 'if true { ' * n + 'echo a' + ' }' * n),
    'an expression of n terms': (1000, lambda n: 'echo $(( %s ))' % ' + '.join(['1'] * n)),
    'recursion n deep': (100, lambda n: 'var f {|n| if $(( $n > 0 )) { f $(( $n - 1 )) } }; f %d' % n),
    'n jobs': (50, lambda n: 'for i @(range %d) { /bin/true & }; wait' % n),
    'n commands run': (50, lambda n: 'for i @(range %d) { /bin/true }' % n),
    'match of n bytes': (20000, lambda n: "var t $(printf %%0%dd 1); if $t :match '*1' { echo y }" % n),
    'match of n bytes, a class': (4000, lambda n: "var t $(printf %%0%dd 1); if $t :match '*0[1]*1' { echo y }" % n),
}


def seconds(cmd, script, cwd):
    path = os.path.join(cwd, 'script.cm')
    with open(path, 'w') as f:
        f.write(script)
    best, status = None, 0
    for _ in range(2):
        a = resource.getrusage(resource.RUSAGE_CHILDREN)
        try:
            status = subprocess.run(cmd + [path], cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL, timeout=60).returncode
        except subprocess.TimeoutExpired:
            return 60.0, -1
        b = resource.getrusage(resource.RUSAGE_CHILDREN)
        t = b.ru_utime + b.ru_stime - a.ru_utime - a.ru_stime
        best = t if best is None else min(best, t)
    return best, status


def main():
    args = sys.argv[1:]
    cm = '--cm' in args
    args = [a for a in args if a != '--cm']
    if cm:
        shells = [[os.path.join(HERE, 'relf64'), os.path.join(HERE, 'kernel64-cm.img')]]
    else:
        shells = [[os.path.abspath(a) if '/' in a else a] for a in args or [os.path.join(HERE, 'relfsh64')]]
    found = 0
    with tempfile.TemporaryDirectory(prefix='scaling-') as d:
        for n in (1000, 8000):
            os.mkdir(os.path.join(d, 'files%d' % n))
            for i in range(n):
                open(os.path.join(d, 'files%d' % n, 'f%d' % (i * 7919 % 100003)), 'w').close()
        for name, (n, make) in (CM if cm else SH).items():
            for cmd in shells:
                small, s1 = seconds(cmd, make(n), d)
                big, s2 = seconds(cmd, make(8 * n), d)
                ratio = big / max(small, 0.001)
                note = '' if s1 == s2 == 0 else '  STATUS %s %s' % (s1, s2)
                if big > 0.05 and ratio > 20:
                    ref = ''
                    if not cm:
                        r1, r2 = seconds(['dash'], make(n), d)[0], seconds(['dash'], make(8 * n), d)[0]
                        ref = '  (dash %.3f s, %.3f s)' % (r1, r2)
                        if r2 > 0.05 and r2 / max(r1, 0.001) > 20 and big < 10 * r2:
                            note += ' as dash'
                    if 'as dash' not in note:
                        note += '  GROWS' + ref
                        found += 1
                print('%-40s %7.3f s %7.3f s  x%5.1f%s' % (name, small, big, ratio, note), flush=True)
    print('scaling: %d case(s) grow faster than their input' % found)
    return found != 0


if __name__ == '__main__':
    sys.exit(main())
