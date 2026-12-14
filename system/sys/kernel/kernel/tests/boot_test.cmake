# Boots KERNEL in QEMU with MODULES as boot modules and checks the serial log.
# The kernel has no disk, so it stops after failing to mount the boot file
# system. With more than one processor (CPUS), each must start. ARGS, when
# set, are more of the kernel's arguments; EXPECT, when set, a pattern that
# the log must have.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true ${ARGS}"
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 8)
file(READ ${LOG} log)
foreach(line "Boot from CPU #0" "Start init thread" "Enable interrupts"
             "Root file system mounted"
             "Init boot module '/boot/system/drivers/net/if/eth_if'"
             "PCI: 6 devices detected"
             "Name: QEMU DVD-ROM"
             "initialize_fs called in afs"
             "Mount boot FS:  afs" "Start init host")
    string(FIND "${log}" "${line}" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR "'${line}' is missing from the boot log:\n${log}")
    endif()
endforeach()
if(CPUS GREATER 1 AND NOT log MATCHES "Total of ${CPUS} processors activated")
    message(FATAL_ERROR "Not all ${CPUS} processors started:\n${log}")
endif()
if(DEFINED EXPECT AND NOT log MATCHES "${EXPECT}")
    message(FATAL_ERROR "The boot log does not have \"${EXPECT}\":\n${log}")
endif()
if(log MATCHES "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|failed to initialize|Could not find symbol|Unknown relocation")
    message(FATAL_ERROR "The boot log reports a failure:\n${log}")
endif()
