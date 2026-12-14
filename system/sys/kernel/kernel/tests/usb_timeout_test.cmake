# Boots KERNEL in QEMU with the buses, the four USB controller drivers and
# the test driver usb_timeout_test as its boot modules (MODULES), with a
# device on a controller of each kind, and reads the driver's verdict from
# the serial log.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -device piix3-usb-uhci,id=uhci -device usb-kbd,bus=uhci.0
            -device pci-ohci,id=ohci -device usb-kbd,bus=ohci.0
            -blockdev driver=null-co,node-name=stick,size=1048576
            -device usb-ehci,id=ehci -device usb-storage,bus=ehci.0,drive=stick
            -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 20)
file(READ ${LOG} log)
foreach(text "usb_timeout_test: passed" "usb_submit_block_packet() -> timeout")
    string(FIND "${log}" "${text}" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR "'${text}' is missing from the log:\n${log}")
    endif()
endforeach()
if(log MATCHES "Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Could not find symbol|Unknown relocation|did not come back from the controller driver")
    message(FATAL_ERROR "The log reports a failure:\n${log}")
endif()
