# /dev/graphics/framebuffer on the system started from the disk that starts
# by itself (DISK): only Limine leaves the screen in a graphics mode, QEMU's
# -kernel does not. PROGRAM, kernel/tests/framebuffer.c, is put on a copy of
# the disk's root (AFSCP) as /framebuffer and run from the shell on the
# serial port (talk_framebuffer.sh), which takes pictures of the screen.
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/run)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
# the root starts 17 MiB into the disk
execute_process(COMMAND ${AFSCP} -o 17825792 ${WORK}/disk.img put ${PROGRAM} /framebuffer
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "afscp could not put the program on the disk:\n${output}")
endif()
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env QEMU_MONITOR=1
            sh ${tests}/image_talk.sh ${WORK}/run ${tests}/talk_framebuffer.sh
            qemu-system-i386 -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
            -display none -vga std -no-reboot -m 512
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/run/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/run/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "The kernel log reports a failure:\n${text}")
endif()
