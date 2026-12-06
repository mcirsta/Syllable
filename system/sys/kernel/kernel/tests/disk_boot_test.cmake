# Boots a disk image (DISK) that holds an installed Syllable 0.6.7 in QEMU,
# with our KERNEL and the drivers in MODULES as boot modules, and checks the
# serial log up to the log-in window. Our afs driver mounts the boot
# partition. The acpi driver comes from the released CD (ACPI), as we do not
# build it yet.
# QEMU runs with -snapshot, so the image is not changed.
#
# docs/milestone-1.md describes how the image is made.
set(modules "${ACPI} /system/drivers/dev/bus/acpi${MODULES}")

file(REMOVE ${LOG})
execute_process(
    COMMAND qemu-system-i386 -kernel ${KERNEL}
            -initrd "${modules}"
            -append "root=/dev/disk/ata/hda/0 debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -drive file=${DISK},format=raw,if=ide,index=0 -snapshot
            -display none -vga std -serial file:${LOG} -no-reboot -m 512
    TIMEOUT ${SECONDS})
file(READ ${LOG} text)
foreach(line "Mount boot FS: /dev/disk/ata/hda/0 afs"
             "AFS filesystem successfully mounted"
             "Starting init..."
             "Appserver Alive"
             "Directory '/system/fonts/' scanned 92 fonts found"
             "IMPS2 mouse detected."
             "Registrar running"
             "boot shell finished")
    string(FIND "${text}" "${line}" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR "'${line}' is missing from the boot log:\n${text}")
    endif()
endforeach()
if(text MATCHES "[Pp]anic|Assertion failure|Could not find symbol|Unknown relocation|Invalid pagefault|Killed by signal|Failed to load boot shell|open_library_file\\(\\) failed")
    message(FATAL_ERROR "The boot log reports a failure:\n${text}")
endif()
