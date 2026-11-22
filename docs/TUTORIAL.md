# rill3 in an hour - a tutorial

rill3 is a shell and a scripting language in one: it runs programs and pipes them as sh does, and
it has values - numbers, lists, maps, functions - so a script needs no Python to hold its data. This
tutorial walks through it in order; docs/REFERENCE.md is the whole of it. Every example here is run by
the test suite (tests/cm/scripts/tutorial.cm), so what it shows is what rill3 does.

Run a script with `bin/cm script.cm`, or start the prompt with `bin/cm` alone. At the prompt TAB
completes names - and after a value its operations: `$l :co` TAB is `$l :count`.

## 1. Commands and words

A line is a command: words separated by blanks. The first word says what runs - a builtin, a function
of yours, a value, or a program. A value first runs as a shell's first word does - a text the program
it names, so `$EDITOR notes.txt` opens the editor - unless `:` and an operation's name follow it, `$l
:count`: that is the value's own.

    echo hello world
    ls /tmp > /dev/null

A word's first character says what it is: `'...'` a text exactly as written, `"..."` a text with
`$values` in it, `$` a value, `[` a list or a map, `{` a block, a digit a number.

    echo 'single: $x stays' "double: $(( 2 + 3 ))"
    # single: $x stays double: 5

## 2. Variables and values

`var` makes a variable, `set` gives it another value; a list's or a map's element changes by the
value's own operation, `$langs :set 1 sh`. A value is never split or globbed: one value, one word.

    var name 'Ada Lovelace'
    var langs [forth rill3]
    var born [year: 1815  city: London]
    $langs :set 1 sh
    echo "$name knows $langs, born in $born[city]"
    # Ada Lovelace knows [forth sh], born in London

`$env` is the environment, a map: `$env[HOME]`, and `$env :get EDITOR vi` for a default. `$args` is the
script's arguments, a list - `$args[0]` the first, `@args` all of them, one word each.

    echo $($args :count) arguments
    # 0 arguments

Numbers are whole; arithmetic and comparison live in `$(( ))`.

    var n 7
    echo $(( $n * 6 )) $(( $n > 5 ))
    # 42 true

## 3. Lists and maps

    var l [3 1 2]
    $l :append 5
    echo $($l :count) $l[0] $l[-1] [@($l :slice 1 3)]
    # 4 3 5 [1 2]
    var m [a: 1]
    $m :set b 2
    for k @($m :keys) { echo $k is $m[$k] }
    echo $($m :get c 0)
    # 0

`:set`, `:append` and `:del` change the list or the map itself, so every variable holding it sees the
change - a function given a list changes its caller's:

    var add-one {|l| $l :append 1 }
    add-one $l
    $m :del a
    echo $l $m
    # [3 1 2 5 1] [b: 2]

A key with a blank in it is quoted, as a text is. What `echo` prints of a list or a map reads back:
pasted into a script, it is the same value.

    var who ["full name": 'Ada Lovelace'  born: 1815]
    echo $who $who["full name"]
    # ["full name": "Ada Lovelace"  born: 1815] Ada Lovelace

A list, a map or a text has operations, written `:` and a name after the value: `$l :count`, `$l :slice
1 3`, `$m :keys`, `$t :split ,`, `$t :upper`; `$m :has a` and `$t :match '*.txt'` give a status, for `if`.
An operation's `:` says it is one, so a value first without it is invoked - a text runs its program, a
list is a command line, a block is called.

`@` spreads a list into words: `@l` is its items, one word each.

## 4. Control

    for x @[1 2 3] { if $(( $x == 2 )) { continue }; echo x $x }
    var i 0
    while $(( $i < 2 )) { set i $(( $i + 1 )) }
    case report.md { *.txt *.md { echo a text file } * { echo something else } }

A condition is a command - a pipeline too, its redirections its own; its status decides. `&&`, `||` and
`!` join commands by status, as sh's do.

    if grep -q root /etc/passwd { echo there is a root }
    if echo hello | grep -q ell { echo a pipeline as a condition }
    false || echo the first failed

## 5. Functions

A function is a block written to a variable, called by the variable's name. `put` gives values back;
`echo` gives text.

    var greet {|who| echo hello $who }
    greet world
    var sq {|x| put $(( $x * $x )) }
    echo $(sq 9)
    # 81

A function is a value: `$sq` is the block itself, to pass on. Blocks keep the variables they see.

    var twice {|f x| put @($f @($f $x)) }
    echo @(twice $sq 3)
    # 81
    var counter {|| var c 0; put { set c $(( $c + 1 )); put $c } }
    var next @(counter)
    echo $($next) $($next)
    # 1 2

A function's required words are its parameters, their number checked; optional ones go in a map, named
at the call. `:with` gives the map its defaults and refuses a key they do not have, so a misspelt option
is an error, not quietly lost.

    var box {|name opts|
        var o @($opts :with [width: 1  height: 1])
        echo "$name: $o[width] by $o[height]"
    }
    box door [height: 2]
    # door: 1 by 2

An object is a map of blocks sharing the variables they close over; `$obj[name] words` calls one.

    var account {|| var total 0; put [add: {|n| set total $(( $total + $n )) }  total: { put $total }] }
    var acct @(account)
    $acct[add] 5
    $acct[add] 7
    echo $($acct[total])
    # 12

## 6. Programs, pipes and captures

Programs and functions mix in one pipeline: between programs flow bytes, between functions values.

    var evens { each x { if $(( $x % 2 == 0 )) { put $x } } }
    printf '1\n2\n3\n4\n' | evens | sort -r
    # 4
    # 2

`each x { ... }` is a loop, as `for` is, over what comes in: the values before it in the pipeline, or,
with nothing before it, stdin's lines - `each line { echo $line } < notes.txt` reads a file a line at a time.

`$(cmd)` is the text a command printed; `@(cmd)` its values, one by one. A program whose name a value
holds runs by the value: `$EDITOR notes.txt`, and `var cc [cc -O2]`, then `$cc main.c` - in a pipeline
too, streaming as any program's stage does. `&` starts a command without waiting; `$job` is the last one
started, and `wait $job` waits for it.

    var shout [tr a-z A-Z]
    echo quiet | $shout
    # QUIET
    sleep 0 &
    wait $job

    var today $(date +%Y)
    var lines [@(printf 'a\nb\n')]
    echo $($lines :count) lines
    # 2 lines

A here-document gives a command lines as its stdin, read as a `"..."` is; `<< 'END'` takes them as
written.

    cat << END
    Dear $name,
    you know $($langs :count) languages.
    END
    # Dear Ada Lovelace,
    # you know 2 languages.

## 7. When things fail

A command that fails stops the script, with its status - unless its status is tested: by `if`,
`while`, `&&`, `||` or `!`. `cmd || true` lets one fail.

    var hits $(grep -c nothing-here /etc/passwd || true)
    echo $hits hits

`trap` runs a block however the script ends - to clean up; `$status` in it is the status it ends with.

    trap { echo cleaned up, status $status } EXIT

## 8. Libraries, and Forth

`source` reads another script once; a name with no `/` is found next to the script or on
`$env[RILL3_PATH]` - rill3's own library, in rill3, is there through `bin/cm`.

`forth` runs Forth in rill3's own image: values go onto its stack, what it leaves comes back.

    echo @(forth '*' 6 7)
    # 42

## Where next

docs/REFERENCE.md has every word, its ten rules first; lib/json.cm and lib/args.cm are rill3 written
in rill3; tests/cm/scripts/ws-*.cm are whole scripts, each a small program to read.
