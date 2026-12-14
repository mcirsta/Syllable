# Boots KERNEL (a Debug build) on two processors in QEMU with the test
# driver debug_checks_test as its only boot module (MODULES), with short
# limits for the watchdog, and checks that each of the checks of
# kernel/debugcheck.c reported what the driver did.
set(CPUS 2)
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
file(REMOVE ${LOG})
execute_process(
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/run_qemu.sh ${LOG} "debug_checks_test: (passed|[0-9]+ checks failed)" 40 ${LOG}
        ${QEMU} -kernel ${KERNEL}
        -initrd "${MODULES}"
        -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true debug_lockup=2 debug_hung_wait=3"
        -display none -no-reboot -m 256
    TIMEOUT 60)
file(READ ${LOG} log)
set(expect
    "Debug checks: lockups after 2 s, lock waits after 3 s"
    "Sleep check: lock_semaphore\\(\\) in an interrupt handler"
    "Sleep check: lock_semaphore\\(\\) with interrupts off, thread [0-9]+ \\(debug_checks_test\\)"
    "Watchdog: thread [0-9]+ \\(debug_checks_waiter\\) has waited [0-9]+ s for the lock debug_checks_lock \\([0-9]+\\), held by thread [0-9]+ \\(debug_checks_holder\\)"
    "Watchdog: processor [0-9]+ took no timer interrupt for 2 s"
    "Watchdog: processor [0-9]+ was here, with interrupts off"
    "debug_checks_test: [1-9][0-9]* delays"
    "debug_checks_test: passed")
foreach(text ${expect})
    if(NOT log MATCHES "${text}")
        message(FATAL_ERROR "'${text}' is missing from the log:\n${log}")
    endif()
endforeach()
# where the processor was: in the driver, after the report
string(FIND "${log}" "was here, with interrupts off" at)
string(SUBSTRING "${log}" ${at} -1 after)
if(NOT after MATCHES "debug_checks_test\\+[0-9a-f]+")
    message(FATAL_ERROR "The watchdog did not say the processor was in the driver:\n${log}")
endif()
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Assertion failure|Could not find symbol|Unknown relocation|general protection fault")
if(log MATCHES "${failure}")
    message(FATAL_ERROR "The log reports a failure:\n${log}")
endif()
