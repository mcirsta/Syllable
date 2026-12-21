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
# SOCKETS, when set, makes them that many packages; QEMU puts them all in
# one, as cores, of which SeaBIOS's MP table lists only the first.
if(SOCKETS)
    set(QEMU qemu-system-i386 -smp ${CPUS},sockets=${SOCKETS})
else()
    set(QEMU qemu-system-i386 -smp ${CPUS})
endif()
# CPU_MODEL, when set, is QEMU's model of processor, as qemu32,+arat.
if(CPU_MODEL)
    list(APPEND QEMU -cpu ${CPU_MODEL})
endif()

# Runs QEMU with the arguments that follow until PATTERN, a pattern of
# grep, shows in LOG, or for SECONDS at most (run_qemu.sh, which also gives
# the Debug kernel twice as long). The kernel log, on the first serial port,
# goes to LOG. A test ends as soon as its result is there, also on a busy
# machine, where a fixed time was too short (open item 195).
function(run_qemu_until pattern seconds)
    file(REMOVE ${LOG})
    execute_process(
        COMMAND sh ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/run_qemu.sh ${LOG} "${pattern}" ${seconds} ${LOG}
                ${QEMU} ${ARGN})
endfunction()
# the end of a boot without a disk, which most tests here make
set(BOOT_END "Failed to load boot shell\\|kernel panic")
