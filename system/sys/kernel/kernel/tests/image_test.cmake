# Boots IMAGE, the CD image of our own system (kernel/CMakeLists.txt), in
# QEMU with our KERNEL and the drivers in MODULES as boot modules. Nothing
# of the released Syllable is used. init puts bash on the first serial
# port; image_talk.sh types at it over that port.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
file(MAKE_DIRECTORY ${WORK})
set(log ${WORK}/kernel.log)
file(REMOVE ${log})
execute_process(
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/image_talk.sh ${WORK} ${CMAKE_CURRENT_LIST_DIR}/talk_shell.sh
            ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "rootfs=iso9660 root=@boot disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
            -cdrom ${IMAGE}
            -display none -vga std -no-reboot -m 512
            -nic user,model=rtl8139
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The shell on the serial port did not answer as expected: ${error}\nIt wrote:\n${text}")
endif()
file(READ ${log} text)
if(text MATCHES "[Pp]anic|Lock order:|KASAN: end of report|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
    message(FATAL_ERROR "The kernel log reports a failure:\n${text}")
endif()
