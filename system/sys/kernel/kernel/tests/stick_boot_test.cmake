# Starts our own system from the disk that starts by itself (DISK, made by
# tools/make-disk.sh) as a USB stick, with no other disk: Limine loads the
# kernel and the drivers from the stick, and the kernel finds its root by
# the disk's identifier (root=PARTUUID=) once the USB bus has found the
# stick, which is later than the kernel first asks.
# The stick is on a USB 2 controller (EHCI), then on a USB 3 controller
# (xHCI), where it is a USB 3 device. On QEMU's USB 1 controller (UHCI)
# the system starts as well, but the BIOS reads so slowly there that
# Limine at times fails to read the stick before the kernel is started.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
foreach(hc ehci xhci)
    if(hc STREQUAL "ehci")
        set(controller -device usb-ehci,id=hc)
    else()
        set(controller -device qemu-xhci,id=hc)
    endif()
    file(MAKE_DIRECTORY ${WORK}/${hc})

    execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/${hc}/disk.img RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Could not copy ${DISK}")
    endif()
    execute_process(
        COMMAND sh ${tests}/image_talk.sh ${WORK}/${hc} ${tests}/talk_stick.sh
                ${QEMU} ${controller}
                -drive if=none,id=stick,file=${WORK}/${hc}/disk.img,format=raw
                -device usb-storage,bus=hc.0,drive=stick,bootindex=0
                -display none -vga std -no-reboot -m 512
        RESULT_VARIABLE result ERROR_VARIABLE error)
    file(READ ${WORK}/${hc}/test.out text)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "The start from the stick on ${hc}: ${error}\nThe shell wrote:\n${text}")
    endif()
    file(READ ${WORK}/${hc}/kernel.log text)
    if(text MATCHES "${failure}")
        message(FATAL_ERROR "The start from the stick on ${hc}: the kernel log reports a failure:\n${text}")
    endif()
    if(NOT text MATCHES "The disk [0-9a-f]+ is /dev/disk/scsi/")
        message(FATAL_ERROR "The start from the stick on ${hc}: the root was not found on a USB disk:\n${text}")
    endif()

    # the root, which starts 17 MiB into the disk, was written to and is sound
    execute_process(COMMAND ${FSCK} -o 17825792 ${WORK}/${hc}/disk.img
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "fsck.afs on the root of the stick after the start on ${hc}:\n${output}")
    endif()
endforeach()
