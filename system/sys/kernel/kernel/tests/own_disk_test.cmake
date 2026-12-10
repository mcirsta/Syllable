# Starts our own system from a disk that can be written. Nothing of the
# released Syllable is used.
#
# DISK is the disk image that the build makes with mkfs.afs. The
# system is started from a copy of it twice: the first time files are
# written, the second time they must be there. The kernel and the drivers
# still come from QEMU, as boot modules.
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/first ${WORK}/second)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
set(disk -drive file=${WORK}/disk.img,format=raw,if=ide,index=0)
set(rest -display none -vga std -no-reboot -m 512)

foreach(step first:talk_disk_write.sh second:talk_disk_read.sh)
    string(REPLACE ":" ";" step ${step})
    list(GET step 0 name)
    list(GET step 1 talk)
    execute_process(
        COMMAND sh ${tests}/image_talk.sh ${WORK}/${name} ${tests}/${talk}
                qemu-system-i386 -kernel ${KERNEL}
                -initrd "${MODULES}"
                -append "rootfs=afs root=/dev/disk/ata/hda/raw disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
                ${disk} ${rest}
        RESULT_VARIABLE result ERROR_VARIABLE error)
    file(READ ${WORK}/${name}/test.out text)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "The ${name} start from the disk: ${error}\nThe shell wrote:\n${text}")
    endif()
    file(READ ${WORK}/${name}/kernel.log text)
    if(text MATCHES "${failure}")
        message(FATAL_ERROR "The ${name} start from the disk: the kernel log reports a failure:\n${text}")
    endif()
endforeach()

execute_process(COMMAND ${FSCK} ${WORK}/disk.img
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.afs on the disk after the two starts:\n${output}")
endif()
# Every file has its name in its inode, the renamed ones the new name, but
# for the one whose inode was full of attributes when it got a long name.
# The indexes hold what the first start left: three of eight files each and
# one of forty.
if(NOT output MATCHES "\n64 values in the indexes")
    message(FATAL_ERROR "The indexes after the two starts:\n${output}")
endif()
if(NOT output MATCHES "\n1 of them do not have their name in the inode")
    message(FATAL_ERROR "The names in the inodes after the two starts:\n${output}")
endif()
