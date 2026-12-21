# The power is cut while our own system writes to its disk: QEMU is stopped
# at a moment when the journal holds entries that do not start at its first
# block (talk_power_cut.sh).
#
# The files that the last round said it had written with fsync() and
# fdatasync() are there after the cut.
#
# The disk is then sound once the journal is written back, in both ways that
# is done: by fsck.afs -r on a copy, and by the driver when the system is
# started from the disk again. After that start the disk must be sound as it
# is, with the journal where it belongs.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/cut ${WORK}/after)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()

function(start name talk)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env DISK_IMAGE=${WORK}/disk.img
                sh ${tests}/image_talk.sh ${WORK}/${name} ${tests}/${talk}
                ${QEMU} -kernel ${KERNEL}
                -initrd "${MODULES}"
                -append "rootfs=afs root=/dev/disk/ata/hda/raw disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
                -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
                -display none -vga std -no-reboot -m 512
        RESULT_VARIABLE result ERROR_VARIABLE error)
    file(READ ${WORK}/${name}/test.out text)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${name}: ${error}\nThe shell wrote:\n${text}")
    endif()
    file(READ ${WORK}/${name}/kernel.log text)
    if(text MATCHES "${failure}")
        message(FATAL_ERROR "${name}: the kernel log reports a failure:\n${text}")
    endif()
    set(log "${text}" PARENT_SCOPE)
endfunction()

function(check name expected)
    execute_process(COMMAND ${FSCK} ${ARGN} ${WORK}/${name}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL expected)
        message(FATAL_ERROR "fsck.afs ${ARGN} ${name} ended with ${result}, not ${expected}:\n${output}")
    endif()
    set(output "${output}" PARENT_SCOPE)
endfunction()

start(cut talk_power_cut.sh)

file(COPY_FILE ${WORK}/disk.img ${WORK}/repaired.img)
check(repaired.img 4)
if(NOT output MATCHES "was not unmounted")
    message(FATAL_ERROR "fsck.afs did not find the journal's entries:\n${output}")
endif()
check(repaired.img 1 -r)
check(repaired.img 0)

start(after talk_power_cut_after.sh)
# the last round that the shell said before the cut: its files of fsync()
# and fdatasync()
file(READ ${WORK}/cut/test.out text)
string(REGEX MATCHALL "round[0-9]+" rounds "${text}")
list(POP_BACK rounds said)
string(REPLACE "round" "" said "${said}")
file(READ ${WORK}/after/test.out text)
foreach(f f d)
    if(NOT text MATCHES "\n${f}${said}=r${said}\r?\n")
        message(FATAL_ERROR "Round ${said} was said before the cut, but /boot/s/${f}${said} does not hold r${said}:\n${text}")
    endif()
endforeach()
message(STATUS "round ${said} said before the cut, and its files are there")
# a file that was being written at the cut is empty or whole, never with
# blocks that held something else before (fs/afs/journal.c afs_order_blocks())
string(REGEX MATCHALL "\n[fd][0-9]+=[^\r\n]*" files "${text}")
foreach(file ${files})
    set(foreign TRUE)
    if(file MATCHES "\n([fd])([0-9]+)=(r([0-9]+))?$")
        if(NOT CMAKE_MATCH_3 OR CMAKE_MATCH_4 EQUAL CMAKE_MATCH_2)
            set(foreign FALSE)
        endif()
    endif()
    if(foreign)
        string(STRIP "${file}" file)
        message(FATAL_ERROR "After the cut /boot/s/${file}: data that is not its own")
    endif()
endforeach()
if(NOT log MATCHES "afs_replay_log\\(\\) [0-9]+ log blocks")
    message(FATAL_ERROR "The driver did not write the journal back:\n${log}")
endif()
check(disk.img 0)
