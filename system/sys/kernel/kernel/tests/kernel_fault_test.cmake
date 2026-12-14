# Boots KERNEL in QEMU with the test driver NAME, kernel_fault_test or
# kernel_fault_irq_test, as its only boot module (MODULES) and checks what
# the log says of the driver's faults in kernel code. After the panic of
# kernel_fault_irq_test the other processors must be stopped, and the
# kernel debugger must still answer on the serial port (run_qemu.sh asks it
# ps and ls_sem when its pattern, here one that never comes, did not show).
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
if(NAME STREQUAL "kernel_fault_irq_test")
    file(REMOVE ${LOG})
    execute_process(
        COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/run_qemu.sh ${LOG} "no such line" 6 ${LOG}
            ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"
            -display none -no-reboot -m 256
        TIMEOUT 30)
else()
    execute_process(
        COMMAND ${QEMU} -kernel ${KERNEL}
                -initrd "${MODULES}"
                -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"
                -display none -serial file:${LOG} -no-reboot -m 256
        TIMEOUT 8)
endif()
file(READ ${LOG} log)
if(NAME STREQUAL "kernel_fault_irq_test")
    set(expect "general protection fault"
        "General protection fault in the kernel, in an interrupt handler"
        "kernel panic")
    # ps's lines, after the panic
    string(FIND "${log}" "kernel panic" at)
    if(at GREATER -1)
        string(SUBSTRING "${log}" ${at} -1 after)
        if(NOT after MATCHES "[0-9][0-9][0-9][0-9][0-9] - [0-9][0-9][0-9][0-9][0-9] ")
            message(FATAL_ERROR "The kernel debugger did not answer ps after the panic:\n${log}")
        endif()
    endif()
    if(CPUS GREATER 1)
        math(EXPR others "${CPUS} - 1")
        list(APPEND expect "Stopped ${others} of ${others} other processors")
    endif()
    set(failure "Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|came back|Could not find symbol|Unknown relocation")
else()
    set(expect "general protection fault" "Divide error" "Illegal instruction"
        "General protection fault in the kernel: the thread [0-9]+ \\(kernel_fault_test\\) is ended"
        "Divide error in the kernel: the thread [0-9]+ \\(kernel_fault_test\\) is ended"
        "Illegal instruction in the kernel: the thread [0-9]+ \\(kernel_fault_test\\) is ended"
        "kernel_fault_test: passed")
    set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|Could not find symbol|Unknown relocation")
endif()
foreach(text ${expect})
    if(NOT log MATCHES "${text}")
        message(FATAL_ERROR "'${text}' is missing from the log:\n${log}")
    endif()
endforeach()
if(log MATCHES "${failure}")
    message(FATAL_ERROR "The log reports a failure:\n${log}")
endif()
