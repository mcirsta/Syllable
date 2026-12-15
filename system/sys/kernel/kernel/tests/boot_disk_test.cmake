# Starts our own system from the disk that starts by itself (DISK, made by
# tools/make-disk.sh): QEMU is given the disk and nothing else. Limine, in
# the first partition, loads the kernel and the drivers from there, and the
# root is the afs volume in the second. The screen has a shell here;
# desktop_test is the start with the desktop.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/start)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
execute_process(COMMAND sh ${tests}/text_mode.sh ${WORK}/disk.img RESULT_VARIABLE result ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not set the text mode on the disk:\n${error}")
endif()
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env QEMU_MONITOR=1
            sh ${tests}/image_talk.sh ${WORK}/start ${tests}/talk_boot_disk.sh
            ${QEMU} -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
            -display none -vga std -no-reboot -m 512
            -nic user,model=rtl8139
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/start/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The start from the disk: ${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/start/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "The start from the disk: the kernel log reports a failure:\n${text}")
endif()
# The network card's driver is not one that Limine loads: the kernel finds
# it in /system/drivers on the root.
if(text MATCHES "Init boot module '[^']*rtl8139'" OR NOT text MATCHES "rtl8139_probe\\(\\) found NIC")
    message(FATAL_ERROR "The start from the disk: the network card's driver did not come from the root:\n${text}")
endif()

# The same disk in a machine that has no PS/2 port, only a USB keyboard:
# the console reads that one too. Once on a USB 1 controller (UHCI) and
# once behind a hub on a USB 3 controller (xHCI).
foreach(hc uhci xhci)
    if(hc STREQUAL "uhci")
        set(usb -usb -device usb-kbd)
    else()
        set(usb -device qemu-xhci,id=xhci -device usb-hub,bus=xhci.0,port=1
                -device usb-kbd,bus=xhci.0,port=1.2)
    endif()
    file(MAKE_DIRECTORY ${WORK}/usb-${hc})
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env QEMU_MONITOR=1
                sh ${tests}/image_talk.sh ${WORK}/usb-${hc} ${tests}/talk_usb_keyboard.sh
                ${QEMU} -M pc,i8042=off ${usb}
                -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
                -display none -vga std -no-reboot -m 512
        RESULT_VARIABLE result ERROR_VARIABLE error)
    file(READ ${WORK}/usb-${hc}/test.out text)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "The start with a USB keyboard on ${hc}: ${error}\nThe shell wrote:\n${text}")
    endif()
    file(READ ${WORK}/usb-${hc}/kernel.log text)
    if(text MATCHES "${failure}")
        message(FATAL_ERROR "The start with a USB keyboard on ${hc}: the kernel log reports a failure:\n${text}")
    endif()
    if(NOT text MATCHES "claimed by USB hid driver")
        message(FATAL_ERROR "The start with a USB keyboard on ${hc}: no USB keyboard was found:\n${text}")
    endif()
    if(hc STREQUAL "xhci" AND NOT text MATCHES "usb_xhci: controller.*Product: QEMU USB Hub.*claimed by USB hid driver")
        message(FATAL_ERROR "The start with a USB keyboard on xhci: the keyboard was not behind a hub on the xHCI controller:\n${text}")
    endif()
endforeach()

# the root, which starts 17 MiB into the disk, was written to and is sound
execute_process(COMMAND ${FSCK} -o 17825792 ${WORK}/disk.img
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.afs on the root of the disk after the start:\n${output}")
endif()
# and afscp reads from it what the system wrote
execute_process(COMMAND ${AFSCP} -o 17825792 ${WORK}/disk.img get /note ${WORK}/note
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "afscp on the root of the disk after the start:\n${output}")
endif()
file(READ ${WORK}/note text)
if(NOT text STREQUAL "kept\n")
    message(FATAL_ERROR "afscp read '${text}' from the root of the disk, not what the system wrote")
endif()
