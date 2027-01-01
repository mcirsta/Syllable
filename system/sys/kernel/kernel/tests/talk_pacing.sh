# Disposable HDA guest only. A shutdown or a shell prompt isn't a pass.
. "$(dirname "$talk")/desktop.sh"
start_server
say 'sh /boot/playback-checks.sh device bench; echo benchend$((42+$?)); echo benchdone$((40+2))\n'
expect 'benchdone42' 600
[ -z "$failed" ] && grep -aEq '^benchend42[[:space:]]*$' "$out" && grep -aq '^playback benchmark passed device' "$out" ||
    { failed="playback benchmark failed"; return 1; }
say 'sh /boot/playback-checks.sh device; echo checkend$((42+$?)); echo checkdone$((40+2))\n'
expect 'checkdone42' 600
[ -z "$failed" ] && grep -aEq '^checkend42[[:space:]]*$' "$out" && grep -aq '^playback checks passed device' "$out" ||
    { failed="playback checks failed"; return 1; }
