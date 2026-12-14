# Boots the Debug KERNEL with PARAM=true, which makes a bug that stops the
# kernel or the thread (kernel/kasan_test.c), and checks that the log has
# REPORT, a frame in FUNCTION among the first four of the report, and END,
# a kernel panic unless given. With KASAN, the report may be KASAN's. With
# more than one processor (CPUS), the bug is made on the last one, and the
# report must come from there.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
execute_process(
    COMMAND ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "debug_port=1 debug_baudrate=115200 debug_plaintext=true ${PARAM}=true"
            -display none -serial file:${LOG} -no-reboot -m 256
    TIMEOUT 15)
execute_process(COMMAND sh ${DECODE} -b ${BUILD} ${LOG}
    OUTPUT_VARIABLE decoded RESULT_VARIABLE result)
file(READ ${LOG} log)
string(FIND "${decoded}" "${REPORT}" start)
if(start EQUAL -1)
    message(FATAL_ERROR "No '${REPORT}':\n${decoded}")
endif()
string(SUBSTRING "${decoded}" ${start} -1 report)
string(REGEX MATCH " [0-3] -> [0-9a-f]+ +([^ <]+ +)?<${FUNCTION} " frame "${report}")
if(NOT frame)
    message(FATAL_ERROR "The report does not name ${FUNCTION}:\n${report}")
endif()
if(CPUS GREATER 1)
    # each line of the log begins with the number of the processor, after
    # the \r of the line before
    math(EXPR last "${CPUS} - 1")
    string(REPLACE "\r" "" lines "${log}")
    string(FIND "${lines}" "${REPORT}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "No '${REPORT}' in the log:\n${log}")
    endif()
    string(SUBSTRING "${lines}" 0 ${at} before)
    string(FIND "${before}" "\n" line REVERSE)
    math(EXPR line "${line} + 1")
    string(SUBSTRING "${lines}" ${line} -1 rest)
    if(NOT rest MATCHES "^${last}:")
        message(FATAL_ERROR "The report is not from processor ${last}:\n${log}")
    endif()
endif()
if(NOT END)
    set(END "kernel panic")
endif()
if(NOT log MATCHES "${END}")
    message(FATAL_ERROR "No '${END}':\n${log}")
endif()
if(KASAN)
    set(other "the self-test came back|UBSan")
else()
    set(other "the self-test came back|UBSan|KASAN: end of report|Sleep check:|Watchdog:")
endif()
if(log MATCHES "${other}")
    message(FATAL_ERROR "The log reports another failure:\n${log}")
endif()
