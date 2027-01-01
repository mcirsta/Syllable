#!/bin/sh
# Offline only. Use a disposable guest. Recovery interrupts its mixer.
set -eu
cd /boot
case "$1" in
    device) events=--events; trace=--trace ;;
    timed) events=--events-timed; trace=--trace-timed ;;
    *) exit 2 ;;
esac
case "${2:-short}" in
    overload)
        PACE_STALL=1 /boot/mixtrace "$trace"
        echo "overload passed $1"
        exit 0 ;;
    bench)
        for i in 1 2 3; do
            if [ "$1" = device ]; then
                /boot/mixcheck --device
                sleep 1
            else
                /boot/mixcheck
            fi
        done
        if [ "$1" = device ]; then
            /boot/pacecheck
        else
            /boot/mixcheck --pace
        fi
        echo "playback benchmark passed $1"
        exit 0 ;;
    short) stress=--stress ;;
    release) stress=--release ;;
    *) exit 2 ;;
esac
/boot/cpu_state
/boot/pacecheck "$stress"
/boot/mixcheck "$events"
if [ "$1" = device ]; then
    /boot/mixcheck --events-timed
    /boot/playercheck --transitions
    /boot/playercheck --recover
else
    /boot/mixcheck --player --transitions
fi
/boot/mixtrace "$trace"
echo "playback checks passed $1"
