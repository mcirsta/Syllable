# Boots KERNEL in QEMU with the dma_test driver as its only boot module and
# reads the driver's verdict from the serial log.
execute_process(
    COMMAND qemu-system-i386 -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 8)
file(READ ${LOG} log)
string(FIND "${log}" "dma_test: passed" pos)
if(pos EQUAL -1)
    message(FATAL_ERROR "'dma_test: passed' is missing from the log:\n${log}")
endif()
if(log MATCHES "Lock order:|Assertion failure|Could not find symbol|Unknown relocation")
    message(FATAL_ERROR "The log reports a failure:\n${log}")
endif()
