# Starts our own system from the disk that starts by itself (DISK, made by
# tools/make-disk.sh): QEMU is given the disk and nothing else. Limine, in
# the first partition, loads the kernel and the drivers from there, and the
# root is the afs volume in the second.
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/start)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env QEMU_MONITOR=1
            sh ${tests}/image_talk.sh ${WORK}/start ${tests}/talk_boot_disk.sh
            qemu-system-i386 -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
            -display none -vga std -no-reboot -m 512
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/start/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The start from the disk: ${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/start/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "The start from the disk: the kernel log reports a failure:\n${text}")
endif()

# The same disk in a machine that has no PS/2 port, only a USB keyboard:
# the console reads that one too.
file(MAKE_DIRECTORY ${WORK}/usb)
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env QEMU_MONITOR=1
            sh ${tests}/image_talk.sh ${WORK}/usb ${tests}/talk_usb_keyboard.sh
            qemu-system-i386 -M pc,i8042=off -usb -device usb-kbd
            -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
            -display none -vga std -no-reboot -m 512
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/usb/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The start with a USB keyboard: ${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/usb/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "The start with a USB keyboard: the kernel log reports a failure:\n${text}")
endif()
if(NOT text MATCHES "claimed by USB hid driver")
    message(FATAL_ERROR "The start with a USB keyboard: no USB keyboard was found:\n${text}")
endif()

# the root, which starts 17 MiB into the disk, was written to and is sound
execute_process(COMMAND ${FSCK} -o 17825792 ${WORK}/disk.img
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.afs on the root of the disk after the start:\n${output}")
endif()
# and afscp reads from it what the system wrote
execute_process(COMMAND ${AFSCP} -o 17825792 ${WORK}/disk.img get /note ${WORK}/note
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "afscp on the root of the disk after the start:\n${output}")
endif()
file(READ ${WORK}/note text)
if(NOT text STREQUAL "kept\n")
    message(FATAL_ERROR "afscp read '${text}' from the root of the disk, not what the system wrote")
endif()
