# Change only a private copy of the ISO root. Leave init present so the
# kernel cannot take the missing-root path used by kernel-only tests.
cmake_minimum_required(VERSION 3.25)
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(LOG "${WORK}/kernel.log")
file(COPY "${BUILD}/image/root/" DESTINATION "${WORK}/cd")
set(profile "${WORK}/cd/etc/cpu-profile")
if(CASE STREQUAL "missing")
    file(REMOVE "${profile}")
elseif(CASE STREQUAL "malformed")
    file(WRITE "${profile}" "i686\nextra")
else()
    message(FATAL_ERROR "Unknown profile case")
endif()
execute_process(COMMAND xorriso -as mkisofs -quiet -R -uid 0 -gid 0
    -o ${WORK}/test.iso ${WORK}/cd COMMAND_ERROR_IS_FATAL ANY)
file(READ "${BUILD}/release_modules.txt" modules)
set(reason "Missing or invalid /etc/cpu-profile")
run_qemu_until("${reason}" 45 -kernel ${BUILD}/kernel/kernel.so -initrd "${modules}"
    -append "rootfs=iso9660 root=@boot disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
    -cdrom ${WORK}/test.iso -display none -vga std -serial null -no-reboot -m 512)
file(READ "${LOG}" text)
string(FIND "${text}" "${reason}" pos)
if(pos EQUAL -1 OR text MATCHES "Starting init|Illegal instruction|kernel panic|Killed by signal")
    message(FATAL_ERROR "Unexpected boot with ${CASE} profile. See ${LOG}")
endif()
