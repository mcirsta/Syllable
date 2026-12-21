# The power is cut while the cache still writes a file of 8 MB whose size the
# journal already has, over blocks that held another file before
# (talk_power_cut_order.sh): after it the file holds its own data or less of
# it, never what the blocks held before (fs/afs/journal.c
# afs_order_blocks()), sync() wrote the size of a file still open
# (fs/afs/afs.c afs_write_dirty_inodes()), and a file of a FAT disk is
# whole after fsync() (fs/fatfs/dosfs.c fatfs_fsync()). The disks are sound
# after the journal is written back.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/cut ${WORK}/after)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
execute_process(COMMAND mkfs.fat -C ${WORK}/fat.img 8192 RESULT_VARIABLE result OUTPUT_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "mkfs.fat could not make ${WORK}/fat.img")
endif()

function(start name talk)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env DISK_IMAGE=${WORK}/disk.img
                sh ${tests}/image_talk.sh ${WORK}/${name} ${tests}/${talk}
                ${QEMU} -kernel ${KERNEL}
                -initrd "${MODULES}"
                -append "rootfs=afs root=/dev/disk/ata/hda/raw disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
                -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
                -drive file=${WORK}/fat.img,format=raw,if=ide,index=1
                -display none -vga std -no-reboot -m 512
        RESULT_VARIABLE result ERROR_VARIABLE error)
    file(READ ${WORK}/${name}/test.out text)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${name}: ${error}\nThe shell wrote:\n${text}")
    endif()
    file(READ ${WORK}/${name}/kernel.log log)
    if(log MATCHES "${failure}")
        message(FATAL_ERROR "${name}: the kernel log reports a failure:\n${log}")
    endif()
    set(text "${text}" PARENT_SCOPE)
endfunction()

start(cut talk_power_cut_order.sh)
start(after talk_power_cut_order_after.sh)
if(NOT text MATCHES "\nfat=300\r?\n")
    message(FATAL_ERROR "After the cut /run/f/c, written to the FAT disk with fsync(), is not whole:\n${text}")
endif()
if(NOT text MATCHES "\nopen=kept\r?\n")
    message(FATAL_ERROR "After the cut /boot/open, open at sync(), does not hold what was written before:\n${text}")
endif()
if(NOT text MATCHES "foreign ([0-9]+) size ([0-9]+) end2")
    message(FATAL_ERROR "No /boot/new after the cut:\n${text}")
endif()
if(NOT CMAKE_MATCH_1 EQUAL 0)
    message(FATAL_ERROR "After the cut /boot/new holds ${CMAKE_MATCH_1} lines that are not its own, in ${CMAKE_MATCH_2} bytes")
endif()
if(CMAKE_MATCH_2 EQUAL 0)
    message(FATAL_ERROR "After the cut /boot/new is empty: the cut came before the journal had its size")
endif()
message(STATUS "after the cut /boot/new holds ${CMAKE_MATCH_2} bytes, all its own")
execute_process(COMMAND ${FSCK} ${WORK}/disk.img RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.afs ended with ${result}:\n${output}")
endif()
execute_process(COMMAND fsck.fat -n ${WORK}/fat.img RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.fat ended with ${result}:\n${output}")
endif()
