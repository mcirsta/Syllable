# Included by every test that starts QEMU: QEMU is its command, with CPUS
# processors. CPUS is given to a test that needs a number of its own; the
# others take SYLLABLE_TEST_CPUS from the environment, for a run of all the
# tests with another number (SYLLABLE_TEST_CPUS=4 ctest), or else 2, as
# real machines have.
if(NOT CPUS)
    set(CPUS $ENV{SYLLABLE_TEST_CPUS})
endif()
if(NOT CPUS)
    set(CPUS 2)
endif()
set(QEMU qemu-system-i386 -smp ${CPUS})
