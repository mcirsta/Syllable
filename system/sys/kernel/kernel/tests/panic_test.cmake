# Boots the Debug KERNEL with PARAM=true, which makes a bug that stops the
# kernel or the thread (kernel/kasan_test.c), and checks that the log has
# REPORT, a frame in FUNCTION among the first four of the report, and END,
# a kernel panic unless given.
execute_process(
    COMMAND qemu-system-i386 -kernel ${KERNEL}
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
if(NOT END)
    set(END "kernel panic")
endif()
if(NOT log MATCHES "${END}")
    message(FATAL_ERROR "No '${END}':\n${log}")
endif()
if(log MATCHES "the self-test came back|UBSan|KASAN: end of report")
    message(FATAL_ERROR "The log reports another failure:\n${log}")
endif()
