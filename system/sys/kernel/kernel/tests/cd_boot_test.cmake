# Boots the released Syllable 0.6.7 installation CD (CD) in QEMU with our
# KERNEL and the boot modules in MODULES_DIR, and checks the serial log.
# The drivers we do not build yet, and the whole userland, come from the CD.
#
# The repository head starts /boot/system/programs/init, and the release has
# /boot/system/bin/init. The test therefore boots a copy of the CD that has
# init in both places. The copy is made once, in WORK.
file(MAKE_DIRECTORY ${WORK})
if(NOT EXISTS ${WORK}/test.iso)
    foreach(file /boot/drivers/dev/bus/acpi /system/drivers/fs/iso9660 /system/bin/init)
        get_filename_component(name ${file} NAME)
        execute_process(
            COMMAND xorriso -osirrox on -indev ${CD} -extract ${file} ${WORK}/${name}
            RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "Could not read ${file} from ${CD}")
        endif()
    endforeach()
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

set(modules "${WORK}/acpi /system/drivers/dev/bus/acpi")
string(APPEND modules ",${MODULES_DIR}/pci /system/drivers/dev/bus/pci")
string(APPEND modules ",${MODULES_DIR}/ata /system/drivers/dev/bus/ata")
string(APPEND modules ",${MODULES_DIR}/ata_pci /system/drivers/dev/hcd/ata_pci")
string(APPEND modules ",${WORK}/iso9660 /system/drivers/fs/iso9660")

set(log ${WORK}/boot.log)
file(REMOVE ${log})
execute_process(
    COMMAND qemu-system-i386 -kernel ${KERNEL}
            -initrd "${modules}"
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
if(text MATCHES "[Pp]anic|Assertion failure|Could not find symbol|Unknown relocation|Invalid pagefault|Killed by signal|Failed to load boot shell")
    message(FATAL_ERROR "The boot log reports a failure:\n${text}")
endif()
