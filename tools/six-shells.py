#!/usr/bin/env python3
"""Run each line of a file as a script of its own in this shell and in six
others, and show where this one stands alone (Iteration 1008).

  python3 tools/six-shells.py [--all | --split] [--shell PATH] FILE | -c SCRIPT

FILE is one of tests/shell/lines/*.txt, or any such: a script a line, the
character ¶ for a newline in it, `## ` before a remark. Shown: the lines
where fewer than three of the others print the same and leave the same
status; with --split those where dash or bash differs, with --all every
line where any does. Standard error is not compared - each shell words its
messages its own way. The six, those of them there are: dash, bash
--posix, yash -o posixlycorrect, mksh, ksh, busybox ash.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHELLS = [('dash', ['dash']), ('bash', ['bash', '--posix']), ('yash', ['yash', '-o', 'posixlycorrect']),
          ('mksh', ['mksh']), ('ksh', ['ksh']), ('ash', ['busybox', 'ash'])]


def run(cmd, script):
    d = tempfile.mkdtemp(prefix='six-')
    env = {'PATH': '/usr/bin:/bin', 'HOME': d, 'LC_ALL': 'C'}
    try:
        # its own session: a script may signal its process group
        r = subprocess.run(cmd + ['-c', script, 'sh0', 'p1', 'p 2'], cwd=d, env=env, stdin=subprocess.DEVNULL,
                           capture_output=True, timeout=10, start_new_session=True)
        return r.stdout.decode('utf-8', 'replace').replace(d, 'D').replace(os.path.basename(d), 'd'), r.returncode
    except subprocess.TimeoutExpired:
        return '<still running after 10 s>', -1
    finally:
        subprocess.run(['chmod', '-R', 'u+rwx', d], stderr=subprocess.DEVNULL)
        shutil.rmtree(d, ignore_errors=True)


def main():
    args = sys.argv[1:]
    show, ours, lines = 'alone', os.path.join(HERE, 'relfsh'), []
    while args:
        a = args.pop(0)
        if a in ('--all', '--split'):
            show = a[2:]
        elif a == '--shell':
            ours = os.path.abspath(args.pop(0))
        elif a == '-c':
            lines.append(args.pop(0))
        elif a.startswith('-'):
            sys.exit(__doc__)
        else:
            lines += [l for l in open(a, encoding='utf-8').read().split('\n') if l and not l.startswith('## ')]
    if not lines:
        sys.exit(__doc__)
    shells = [(n, c) for n, c in SHELLS if shutil.which(c[0])]
    shown = 0
    for line in lines:
        script = line.replace('¶', '\n')
        mine = run([ours], script)
        others = {}
        for name, cmd in shells:
            others.setdefault(run(cmd, script), []).append(name)
        same = others.get(mine, [])
        if show == 'alone' and len(same) >= min(3, len(shells)) or same == [n for n, _ in shells]:
            continue
        if show == 'split' and 'dash' in same and 'bash' in same:
            continue
        shown += 1
        print(line)
        print('    %-24s %r' % (','.join(['this shell'] + same), mine))
        for o, names in others.items():
            if o != mine:
                print('    %-24s %r' % (','.join(names), o))
    print('six-shells: %d line(s), %d shown, against %s' % (len(lines), shown, ' '.join(n for n, _ in shells)))


main()
