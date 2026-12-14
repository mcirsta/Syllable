# Puts our own system on an empty disk with the install library, then starts
# that disk alone. The first start is the disk that starts by itself (DISK)
# with a CD holding the test's program (ISO, from kernel/tests/install.c)
# and the empty disk; the program installs the running system on it
# (talk_install.sh). The second start is the new disk, on its own: Limine
# starts from it and the kernel finds the root by the new identifier
# (talk_installed.sh). On the build host, both of its partitions are then
# checked: the boot partition by fsck.fat, the root by fsck.afs.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
# a call that got a kernel address: dd loads the BIOS disk driver, whose
# realint() is the kernel's own system call made in a Linux-shaped program
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call|got kernel address")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/install ${WORK}/installed)
execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/install/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
execute_process(COMMAND truncate -s 256M ${WORK}/target.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not make ${WORK}/target.img")
endif()

execute_process(
    COMMAND sh ${tests}/image_talk.sh ${WORK}/install ${tests}/talk_install.sh
            ${QEMU}
            -drive file=${WORK}/install/disk.img,format=raw,if=ide,index=0
            -drive file=${ISO},media=cdrom,if=ide,index=1
            -drive file=${WORK}/target.img,format=raw,if=ide,index=2
            -display none -vga std -no-reboot -m 512
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/install/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The install: ${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/install/kernel.log log)
if(log MATCHES "${failure}")
    message(FATAL_ERROR "The install: the kernel log reports a failure:\n${log}")
endif()

# the identifier the new disk got, which its limine.conf must name
execute_process(COMMAND od -A n -t x4 -j 440 -N 4 ${WORK}/target.img
    OUTPUT_VARIABLE id OUTPUT_STRIP_TRAILING_WHITESPACE)
string(STRIP "${id}" id)
if(NOT id MATCHES "^[0-9a-f]+$" OR id STREQUAL "00000000")
    message(FATAL_ERROR "The new disk has no identifier: '${id}'")
endif()

execute_process(
    COMMAND sh ${tests}/image_talk.sh ${WORK}/installed ${tests}/talk_installed.sh
            ${QEMU}
            -drive file=${WORK}/target.img,format=raw,if=ide,index=0
            -display none -vga std -no-reboot -m 512
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/installed/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The start of the installed disk: ${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/installed/kernel.log log)
if(log MATCHES "${failure}")
    message(FATAL_ERROR "The start of the installed disk: the kernel log reports a failure:\n${log}")
endif()
if(NOT log MATCHES "The disk ${id} is /dev/disk/ata/hda")
    message(FATAL_ERROR "The installed disk did not start from its own root (identifier ${id}):\n${log}")
endif()

# both partitions are sound: the boot partition from 1 MiB, 16 MiB long,
# and the root from 17 MiB
execute_process(COMMAND dd if=${WORK}/target.img of=${WORK}/boot.fat bs=512 skip=2048 count=32768 status=none
    RESULT_VARIABLE result)
execute_process(COMMAND ${FSCK_FAT} -n ${WORK}/boot.fat
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.fat on the installed boot partition:\n${output}")
endif()
execute_process(COMMAND ${FSCK} -o 17825792 ${WORK}/target.img
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.afs on the installed root:\n${output}")
endif()
