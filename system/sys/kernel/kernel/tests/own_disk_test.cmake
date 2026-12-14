# Starts our own system from a disk that can be written. Nothing of the
# released Syllable is used.
#
# DISK is the disk image that the build makes with mkfs.afs. The
# system is started from a copy of it twice: the first time files are
# written, the second time they must be there. The kernel and the drivers
# still come from QEMU, as boot modules.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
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
                ${QEMU} -kernel ${KERNEL}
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
# The indexes hold what the two starts left: three of eight files each, one
# of forty and one of five.
if(NOT output MATCHES "\n69 values in the indexes")
    message(FATAL_ERROR "The indexes after the two starts:\n${output}")
endif()
# The first start gave note a rating and a title before there were indexes
# of them: fsck.afs -r puts the two values in, and the volume is sound.
execute_process(COMMAND ${FSCK} -r ${WORK}/disk.img
    RESULT_VARIABLE result OUTPUT_VARIABLE filled ERROR_VARIABLE filled)
if(NOT result EQUAL 1 OR NOT filled MATCHES "\n2 values were added to the indexes")
    message(FATAL_ERROR "fsck.afs -r on the disk after the two starts (${result}):\n${filled}")
endif()
execute_process(COMMAND ${FSCK} ${WORK}/disk.img
    RESULT_VARIABLE result OUTPUT_VARIABLE filled ERROR_VARIABLE filled)
if(NOT result EQUAL 0 OR NOT filled MATCHES "\n71 values in the indexes")
    message(FATAL_ERROR "fsck.afs on the disk after -r filled the indexes (${result}):\n${filled}")
endif()
# Every file has its name in its inode, the renamed ones the new name.
if(output MATCHES "name in the inode")
    message(FATAL_ERROR "The names in the inodes after the two starts:\n${output}")
endif()

# A damaged index is found: a key of the index of titles, name4 before
# name5, becomes nameX, which is not where it belongs and not what the file
# has. (The last place the keys are found: the journal may have the node.)
file(COPY_FILE ${WORK}/disk.img ${WORK}/bad.img)
execute_process(COMMAND sh -c "printf X | dd of=bad.img bs=1 conv=notrunc seek=$(( $(LC_ALL=C grep -boaP 'name4[\\x00-\\xff]{8}name5' disk.img | awk -F'[^0-9]' '{n=$1} END{print n}') + 4 ))"
    WORKING_DIRECTORY ${WORK} RESULT_VARIABLE result ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not damage the index")
endif()
execute_process(COMMAND ${FSCK} ${WORK}/bad.img
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 4 OR NOT output MATCHES "Index 'title'")
    message(FATAL_ERROR "fsck.afs on a damaged index (${result}):\n${output}")
endif()
