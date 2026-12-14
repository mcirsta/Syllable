# Boots the released Syllable 0.6.7 installation CD (CD) in QEMU with our
# KERNEL and the drivers in MODULES as boot modules, and checks the serial
# log. The drivers we do not build yet, and the whole userland, come from the
# CD.
#
# The repository head starts /boot/system/programs/init, and the release has
# /boot/system/bin/init. The test therefore boots a copy of the CD that has
# init in both places. The copy is made once, in WORK.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
file(MAKE_DIRECTORY ${WORK})
if(NOT EXISTS ${WORK}/test.iso)
    execute_process(
        COMMAND xorriso -osirrox on -indev ${CD}
                -extract /system/bin/init ${WORK}/init
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Could not read /system/bin/init from ${CD}")
    endif()
    execute_process(
        COMMAND xorriso -indev ${CD} -outdev ${WORK}/test.iso
                -boot_image any discard
                -map ${WORK}/init /system/programs/init -commit
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(NOT result EQUAL 0)
        file(REMOVE ${WORK}/test.iso)
        message(FATAL_ERROR "Could not write ${WORK}/test.iso")
    endif()
endif()

set(log ${WORK}/boot.log)
file(REMOVE ${log})
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "rootfs=iso9660 root=@boot disable_config=true debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -cdrom ${WORK}/test.iso
            -display none -vga std -serial file:${log} -no-reboot -m 512
    TIMEOUT ${SECONDS})
file(READ ${log} text)
foreach(line "Mount boot FS: @boot iso9660"
             "Starting init..."
             "Appserver Alive"
             "Directory '/system/fonts/' scanned 3 fonts found"
             "Falling back to VESA 2.0 driver"
             "IMPS2 mouse detected."
             "boot shell finished")
    string(FIND "${text}" "${line}" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR "'${line}' is missing from the boot log:\n${text}")
    endif()
endforeach()
if(text MATCHES "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Could not find symbol|Unknown relocation|Invalid pagefault|Killed by signal|Failed to load boot shell")
    message(FATAL_ERROR "The boot log reports a failure:\n${text}")
endif()
