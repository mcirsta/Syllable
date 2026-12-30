#!/bin/sh
# Preserve executable modes when passing the two test sets between CI jobs.
set -eu
tar -czf "$2" -C "$1" cpu-profile kernel/kernel.so host/afscp image/syllable.img \
    disk_programs/desk disk_programs/renderer cxx_test/cxx cxx_dynamic_test/cxx \
    cpu_state_test/cpu_state cpu_state_dynamic_test/cpu_state libs_test/libs \
    libsyllable_test/libsyllable jpeg_test/jpeg
