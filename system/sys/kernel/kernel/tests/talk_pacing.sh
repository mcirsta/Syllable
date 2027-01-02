# Disposable HDA guest only. A shutdown or a shell prompt isn't a pass.
. "$(dirname "$talk")/desktop.sh"
start_server
if [ "$VIDEO_MODE" = commands ]; then
    say 'sh /boot/playback-checks.sh device commands; echo cmdend$((42+$?)); echo cmddone$((40+2))\n'
    expect 'cmddone42' 90
    log="$work/kernel.log"
    [ -z "$failed" ] && ! grep -aq "HDA: Timeout waiting for response" "$log" &&
        grep -aEq '^cmdend42[[:space:]]*$' "$out" && grep -aq '^playback commands passed device' "$out" &&
        [ "$(grep -ac 'HDA test fault=1 pending=0 result=0' "$log")" = 1 ] &&
        [ "$(grep -ac 'HDA test fault=2 pending=1 result=0' "$log")" = 1 ] &&
        [ "$(grep -ac 'HDA test fault=3 pending=1 result=-' "$log")" = 3 ] &&
        [ "$(grep -ac 'HDA test fault=4 pending=1 result=-' "$log")" = 2 ] &&
        [ "$(grep -ac 'HDA: codec recovered initial=0' "$log")" = 2 ] &&
        [ "$(grep -ac 'HDA: codec recovered initial=1' "$log")" = 1 ] &&
        [ "$(grep -ac 'HDA: codec recovery failed' "$log")" = 1 ] &&
        grep -aEq 'HDA codec commands=.* expired=7[[:space:]]*$' "$log" ||
        { failed="codec command checks failed"; return 1; }
    return 0
fi
if [ "$VIDEO_MODE" = resume ]; then
    say 'sh /boot/playback-checks.sh device resume; echo pmend$((42+$?)); echo pmdone$((40+2))\n'
    expect 'pmdone42' 90
    [ -z "$failed" ] && grep -aEq '^pmend42[[:space:]]*$' "$out" && grep -aq '^playback resume passed device' "$out" &&
        [ "$(grep -ac 'HDA resume test status=0' "$work/kernel.log")" = 2 ] ||
        { failed="playback resume failed"; return 1; }
    return 0
fi
if [ "$VIDEO_MODE" = soak ]; then
    say 'sh /boot/playback-checks.sh device soak; echo soakend$((42+$?)); echo soakdone$((40+2))\n'
    expect 'soakdone42' 900
    [ -z "$failed" ] && grep -aEq '^soakend42[[:space:]]*$' "$out" && grep -aq '^playback soak passed device' "$out" &&
        ! grep -aq 'HDA: Timeout waiting for response' "$work/kernel.log" ||
        { failed="playback soak failed"; return 1; }
    if grep -aEq '^(sustained |companion |soak passed ).*(underruns|recoveries)=[1-9]' "$out"; then
        echo "Playback completed with interruptions. Review the stream counters in $out" >&2
    fi
    return 0
fi
say 'sh /boot/playback-checks.sh device bench; echo benchend$((42+$?)); echo benchdone$((40+2))\n'
expect 'benchdone42' 600
[ -z "$failed" ] && grep -aEq '^benchend42[[:space:]]*$' "$out" && grep -aq '^playback benchmark passed device' "$out" ||
    { failed="playback benchmark failed"; return 1; }
say 'sh /boot/playback-checks.sh device; echo checkend$((42+$?)); echo checkdone$((40+2))\n'
expect 'checkdone42' 600
[ -z "$failed" ] && grep -aEq '^checkend42[[:space:]]*$' "$out" && grep -aq '^playback checks passed device' "$out" ||
    { failed="playback checks failed"; return 1; }
