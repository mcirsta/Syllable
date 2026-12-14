# Boots KERNEL in QEMU with the test driver NAME as its only boot module
# (MODULES) and reads the driver's verdict from the serial log.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 8)
file(READ ${LOG} log)
string(FIND "${log}" "${NAME}: passed" pos)
if(pos EQUAL -1)
    message(FATAL_ERROR "'${NAME}: passed' is missing from the log:\n${log}")
endif()
if(log MATCHES "Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Could not find symbol|Unknown relocation")
    message(FATAL_ERROR "The log reports a failure:\n${log}")
endif()
