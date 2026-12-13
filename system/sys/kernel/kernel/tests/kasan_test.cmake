# Boots the Debug KERNEL with kasan_test=true, which makes one bug of each
# kind that KASAN finds (kernel/kasan_test.c), and with the driver
# kasan_driver_test, which makes some in a driver; checks that each is
# reported, in that order, in the function that has it, and nothing else.
# With more than one processor (CPUS), the kernel's own bugs are made on
# the last one, and their reports must say so.
# The kernel has no disk, so it stops after failing to mount the boot file
# system.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true kasan_test=true"
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 15)
execute_process(COMMAND sh ${DECODE} -b ${BUILD} ${LOG}
    OUTPUT_VARIABLE decoded RESULT_VARIABLE result)
file(READ ${LOG} log)
if(NOT log MATCHES "KASAN: the self-test is done")
    message(FATAL_ERROR "The self-test did not end:\n${log}")
endif()
if(NOT log MATCHES "kasan_driver_test: done")
    message(FATAL_ERROR "The driver's test did not end:\n${log}")
endif()

# What each report begins with, and the function that it names in its first
# frame, or its second for a string function of lib/string.c; a frame in a
# driver names the driver and the address in it first
set(expected
    "out of bounds of a kmalloc() block@kasan_test_kmalloc_right"
    "out of bounds of a kmalloc() block@kasan_test_kmalloc_left"
    "out of bounds of a kmalloc() block@kasan_test_large_right"
    "use after kfree()@kasan_test_use_after_free"
    "use after kfree()@kasan_test_large_use_after_free"
    "kfree() of a block that is freed already@kasan_test_double_free"
    "kfree() of memory that kmalloc() did not give@kasan_test_bad_free"
    "out of bounds of a stack variable@kasan_test_stack"
    "use of a stack variable out of its scope@kasan_test_scope"
    "out of bounds of an alloca() block@kasan_test_alloca"
    "out of bounds of a global variable@kasan_test_global"
    "out of bounds of a kmalloc() block@kasan_test_memcpy"
    "out of bounds of a kmalloc() block@kasan_test_strcpy"
    "out of bounds of a kmalloc() block@kasan_test_strcpy_again"
    "use of a free object of a pool@kasan_test_pool"
    "use after kfree()@kasan_test_atomic"
    "out of bounds of a kmalloc() block@kasan_test_bit"
    "use of a free page@kasan_test_free_page"
    "out of bounds of a kmalloc() block@kasan_driver_test_kmalloc"
    "use after kfree()@kasan_driver_test_use_after_free"
    "out of bounds of a global variable@kasan_driver_test_global"
    "out of bounds of a stack variable@kasan_driver_test_stack"
    "out of bounds of a kmalloc() block@kasan_driver_test_memcpy")
math(EXPR last "${CPUS} - 1")
set(rest "${decoded}")
foreach(entry ${expected})
    string(FIND "${entry}" "@" at)
    string(SUBSTRING "${entry}" 0 ${at} bug)
    math(EXPR at "${at} + 1")
    string(SUBSTRING "${entry}" ${at} -1 function)
    string(FIND "${rest}" "KASAN: ${bug}" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "No report '${bug}' for ${function}:\n${decoded}")
    endif()
    string(SUBSTRING "${rest}" ${start} -1 rest)
    string(FIND "${rest}" "KASAN: end of report" end)
    if(end EQUAL -1)
        message(FATAL_ERROR "The report '${bug}' has no end:\n${decoded}")
    endif()
    string(SUBSTRING "${rest}" 0 ${end} report)
    string(REGEX MATCH " [01] -> [0-9a-f]+ +([^ <]+ +)?<${function} " frame "${report}")
    if(NOT frame)
        message(FATAL_ERROR "The report '${bug}' does not begin in ${function}:\n${report}")
    endif()
    # a decoded frame begins with the line's number in the log and the
    # number of the processor
    if(CPUS GREATER 1 AND function MATCHES "^kasan_test_" AND
       NOT report MATCHES "\n[0-9]+:${last}:[^\n]* [01] -> [0-9a-f]+ +<${function} ")
        message(FATAL_ERROR "The report '${bug}' is not from processor ${last}:\n${report}")
    endif()
    string(SUBSTRING "${rest}" ${end} -1 rest)
endforeach()

string(REGEX MATCHALL "KASAN: end of report" ends "${log}")
list(LENGTH ends count)
list(LENGTH expected wanted)
if(NOT count EQUAL wanted)
    message(FATAL_ERROR "${count} reports, where ${wanted} were made:\n${decoded}")
endif()
if(log MATCHES "[Pp]anic|Lock order:|Assertion failure|general protection fault|in the kernel: the thread|UBSan")
    message(FATAL_ERROR "The boot log reports a failure:\n${log}")
endif()
