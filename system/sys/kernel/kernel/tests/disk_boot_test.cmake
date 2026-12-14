# Boots a disk image (DISK) that holds an installed Syllable 0.6.7 in QEMU,
# with our KERNEL and the drivers in MODULES as boot modules, and checks the
# serial log up to the log-in window. Our afs driver mounts the boot
# partition.
# QEMU runs with -snapshot, so the image is not changed.
#
# With HARDWARE set, QEMU also gets the USB, network and sound hardware that
# we have drivers for. The kernel starts each of these drivers twice (see
# REBUILT_DRIVERS), so this also checks that they can be stopped. The image
# was installed without these network cards, so the boot script stops at a
# "network configuration has changed" dialog; the end of the script is
# checked only without HARDWARE.
#
# The test ends when every expected line is in the log, in whatever order
# they came.
#
# docs/milestone-1.md describes how the image is made.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(lines "Mount boot FS: /dev/disk/ata/hda/0 afs"
          "AFS filesystem successfully mounted"
          "Starting init..."
          "Appserver Alive"
          "Directory '/system/fonts/' scanned 92 fonts found"
          "IMPS2 mouse detected."
          "Registrar running")
set(hardware "")
if(HARDWARE)
    set(stick ${LOG}.stick.img)
    if(NOT EXISTS ${stick})
        execute_process(COMMAND truncate -s 8M ${stick})
    endif()
    set(hardware
        -usb -device usb-ehci,id=ehci -device pci-ohci,id=ohci
        -device usb-mouse,bus=usb-bus.0
        -drive if=none,id=stick,file=${stick},format=raw
        -device usb-storage,bus=ehci.0,drive=stick
        -nic user,model=rtl8139 -nic user,model=ne2k_pci
        -nic user,model=pcnet -nic user,model=i82559er -nic user,model=tulip
        -audiodev none,id=audio -device ES1370,audiodev=audio
        -device intel-hda -device hda-duplex,audiodev=audio)
    list(APPEND lines
        "ACPI: Register driver ACPI Processor Driver"
        "USB UHCI at I/O"
        "OHCI: USB OHCI at membase"
        "EHCI: USB 2.0 enabled"
        "USB: Device claimed by USB hid driver"
        "USB: Device claimed by USB disk driver"
        "Create node: net/eth/rtl8139-0"
        "NE2000 found at"
        "pcnet32: PCnet/PCI II 79C970A"
        "EtherExpress Pro100 82559ER"
        "Create node: net/eth/tulip-0"
        "found es1370 at io"
        "Codec mask 1"
        # the media server has tried the sound card
        "es1370_release")
else()
    list(APPEND lines "boot shell finished")
endif()

file(REMOVE ${LOG})
string(REPLACE ";" "\n" wanted "${lines}")
file(WRITE ${LOG}.lines "${wanted}\n")
execute_process(
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/run_qemu.sh ${LOG} @${LOG}.lines ${SECONDS} ${LOG}
            ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "root=/dev/disk/ata/hda/0 debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -drive file=${DISK},format=raw,if=ide,index=0 -snapshot
            -display none -vga std -no-reboot -m 512
            ${hardware})
file(READ ${LOG} text)
foreach(line IN LISTS lines)
    string(FIND "${text}" "${line}" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR "'${line}' is missing from the boot log:\n${text}")
    endif()
endforeach()
if(text MATCHES "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Could not find symbol|Unknown relocation|Invalid pagefault|already claimed|Killed by signal|Failed to load boot shell|open_library_file\\(\\) failed")
    message(FATAL_ERROR "The boot log reports a failure:\n${text}")
endif()
