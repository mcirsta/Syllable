# No userspace instruction may execute before the profile check.
if(NOT CPU_MODEL)
    set(CPU_MODEL pentium3)
endif()
set(CPUS 1)
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(reason "This installation requires SSE2. Please install the Syllable i686 edition.")
run_qemu_until("${reason}" 45 -drive file=${DISK},format=raw,snapshot=on
    -display none -vga std -serial null -no-reboot -m 512)
file(READ "${LOG}" text)
string(FIND "${text}" "${reason}" pos)
if(pos EQUAL -1 OR text MATCHES "Starting init|Illegal instruction|kernel panic|Killed by signal")
    message(FATAL_ERROR "SSE2 image did not stop safely on ${CPU_MODEL}. See ${LOG}")
endif()
