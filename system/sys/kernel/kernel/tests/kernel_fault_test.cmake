# Boots KERNEL in QEMU with the test driver NAME, kernel_fault_test or
# kernel_fault_irq_test, as its only boot module (MODULES) and checks what
# the log says of the driver's faults in kernel code.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 8)
file(READ ${LOG} log)
if(NAME STREQUAL "kernel_fault_irq_test")
    set(expect "general protection fault"
        "General protection fault in the kernel, in an interrupt handler"
        "kernel panic")
    set(failure "Lock order:|KASAN: end of report|Assertion failure|came back|Could not find symbol|Unknown relocation")
else()
    set(expect "general protection fault" "Divide error" "Illegal instruction"
        "General protection fault in the kernel: the thread [0-9]+ \\(kernel_fault_test\\) is ended"
        "Divide error in the kernel: the thread [0-9]+ \\(kernel_fault_test\\) is ended"
        "Illegal instruction in the kernel: the thread [0-9]+ \\(kernel_fault_test\\) is ended"
        "kernel_fault_test: passed")
    set(failure "[Pp]anic|Lock order:|KASAN: end of report|Assertion failure|Could not find symbol|Unknown relocation")
endif()
foreach(text ${expect})
    if(NOT log MATCHES "${text}")
        message(FATAL_ERROR "'${text}' is missing from the log:\n${log}")
    endif()
endforeach()
if(log MATCHES "${failure}")
    message(FATAL_ERROR "The log reports a failure:\n${log}")
endif()
