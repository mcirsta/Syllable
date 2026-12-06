# Boots the installed Syllable 0.6.7 of DISK in QEMU, with our KERNEL and
# the drivers in MODULES as boot modules, and puts BASH on the first serial
# port with CONSOLE (kernel/tests/console.c). serial_talk.sh then types at
# it over that port: the port must behave as a terminal.
#
# The image needs the test hook that docs/milestone-1.md describes.
file(REMOVE_RECURSE ${WORK}/cd)
file(MAKE_DIRECTORY ${WORK}/cd)
configure_file(${CMAKE_CURRENT_LIST_DIR}/serial_test.sh ${WORK}/cd/test.sh COPYONLY)
file(COPY ${BASH} ${CONSOLE} DESTINATION ${WORK}/cd)
execute_process(
    COMMAND xorriso -as mkisofs -quiet -R -o ${WORK}/test.iso ${WORK}/cd
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not write ${WORK}/test.iso")
endif()

set(log ${WORK}/kernel.log)
file(REMOVE ${log})
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env BASH_EDITING=${EDITING}
            sh ${CMAKE_CURRENT_LIST_DIR}/serial_talk.sh ${WORK}
            qemu-system-i386 -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "root=/dev/disk/ata/hda/0 debug_port=2 debug_baudrate=115200 debug_plaintext=true"
            -drive file=${DISK},format=raw,if=ide,index=0 -snapshot
            -drive file=${WORK}/test.iso,media=cdrom,if=ide,index=1
            -display none -vga std -no-reboot -m 512
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The shell on the serial port did not answer as expected: ${error}\nIt wrote:\n${text}")
endif()
file(READ ${log} text)
if(text MATCHES "[Pp]anic|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
    message(FATAL_ERROR "The kernel log reports a failure:\n${text}")
endif()
