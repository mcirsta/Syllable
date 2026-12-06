# Boots a disk image (DISK) that holds an installed Syllable 0.6.7 in QEMU,
# with our KERNEL and the drivers in MODULES as boot modules, and runs SCRIPT
# in it. The script runs PROGRAM, a static program linked against our musl,
# which uses the Linux-shaped system calls. The output must contain the text
# of the file EXPECT. The files in the list EXTRA, if any, are put beside the
# program.
#
# The image needs the test hook that docs/milestone-1.md describes; see
# network_test.cmake.
file(REMOVE_RECURSE ${WORK}/cd)
file(MAKE_DIRECTORY ${WORK}/cd)
configure_file(${SCRIPT} ${WORK}/cd/test.sh COPYONLY)
file(COPY ${PROGRAM} DESTINATION ${WORK}/cd)
if(EXTRA)
    file(COPY ${EXTRA} DESTINATION ${WORK}/cd)
endif()
execute_process(
    COMMAND xorriso -as mkisofs -quiet -R -o ${WORK}/test.iso ${WORK}/cd
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not write ${WORK}/test.iso")
endif()

set(log ${WORK}/kernel.log)
set(out ${WORK}/test.out)
file(REMOVE ${log} ${out})
execute_process(
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/run_qemu.sh ${out} "TEST END" ${SECONDS}
            qemu-system-i386 -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "root=/dev/disk/ata/hda/0 debug_port=2 debug_baudrate=115200 debug_plaintext=true"
            -drive file=${DISK},format=raw,if=ide,index=0 -snapshot
            -drive file=${WORK}/test.iso,media=cdrom,if=ide,index=1
            -display none -vga std -serial file:${out} -serial file:${log}
            -no-reboot -m 512)
file(READ ${log} text)
if(text MATCHES "[Pp]anic|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
    message(FATAL_ERROR "The kernel log reports a failure:\n${text}")
endif()

file(READ ${out} text)
string(REPLACE "\r" "" text "${text}")
if(NOT text MATCHES "TEST BEGIN")
    message(FATAL_ERROR "The test script did not run. Does the image have the test hook?")
endif()
file(READ ${EXPECT} expect)
string(FIND "${text}" "${expect}" pos)
if(pos EQUAL -1)
    message(FATAL_ERROR "The program did not run as expected. Wanted:\n${expect}\nGot:\n${text}")
endif()
