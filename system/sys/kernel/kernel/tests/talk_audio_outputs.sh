# Stage 3I only. Use a disposable guest. The recovery test ends its mixer.
. "$(dirname "$talk")/desktop.sh"
start_server
say 'set -- /dev/audio/hda_*_pcm; echo controllers$#\n'
expect 'controllers2' 30
say 'ok=0; for f in /dev/audio/hda_*_pcm; do /boot/pcm "$f" --signal && ok=$((ok+1)); done; echo passed$ok\n'
expect 'passed2' 60
say '/boot/mixcheck --select; echo pick$((42+$?))\n'
expect 'selection passed count=2' 45
expect 'pick42' 10
say '/boot/playercheck --recover; echo recover$((42+$?))\n'
expect 'recover42' 90
say 'sleep 1; /boot/mixcheck --device && /boot/playercheck --sustained; echo outputs$((42+$?))\n'
expect 'outputs42' 240
