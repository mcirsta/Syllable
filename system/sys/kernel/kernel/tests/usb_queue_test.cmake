# Boots KERNEL in QEMU with the buses, the UHCI driver and the test driver
# usb_queue_test as its boot modules (MODULES), with a keyboard on a UHCI
# controller, and reads the driver's verdict from the serial log.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -device piix3-usb-uhci,id=uhci -device usb-kbd,bus=uhci.0
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 20)
file(READ ${LOG} log)
string(FIND "${log}" "usb_queue_test: passed" pos)
if(pos EQUAL -1)
    message(FATAL_ERROR "'usb_queue_test: passed' is missing from the log:\n${log}")
endif()
if(log MATCHES "Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Could not find symbol|Unknown relocation|did not come back from the controller driver|UHCI: ENXIO")
    message(FATAL_ERROR "The log reports a failure:\n${log}")
endif()
