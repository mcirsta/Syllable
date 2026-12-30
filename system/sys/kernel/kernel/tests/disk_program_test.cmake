# A program on the system started from the disk that starts by itself
# (DISK), for what only that system has: the screen that Limine left in a
# graphics mode, which QEMU's -kernel does not set, and QEMU's monitor.
# PROGRAM, if given, is put on a copy of the disk's root (AFSCP) as /NAME,
# where NAME is its file name. PROGRAMS adds several in one boot.
# The shell on the serial port runs what
# TALK, a script for image_talk.sh, says. QEMU_ARGS are added to QEMU's command,
# and TALK_ENV (NAME=VALUE) to TALK's environment. The screen has a shell,
# or the desktop with DESKTOP.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/run)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
if(NOT RAM)
    set(RAM 512)
endif()
if(SWAP)
    set(boot_option enable_swap=true)
endif()
if(NOT DESKTOP)
    execute_process(COMMAND sh ${tests}/text_mode.sh ${WORK}/disk.img ${boot_option} RESULT_VARIABLE result ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Could not set the text mode on the disk:\n${error}")
    endif()
endif()
# the root starts 17 MiB into the disk
if(DEFINED PROGRAM)
    list(APPEND PROGRAMS "${PROGRAM}")
endif()
foreach(program IN LISTS PROGRAMS)
    get_filename_component(name "${program}" NAME)
    execute_process(COMMAND ${AFSCP} -o 17825792 ${WORK}/disk.img put "${program}" /${name}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "afscp could not put the program on the disk:\n${output}")
    endif()
endforeach()
separate_arguments(qemu_args UNIX_COMMAND "${QEMU_ARGS}")
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env QEMU_MONITOR=1 ${TALK_ENV}
            sh ${tests}/image_talk.sh ${WORK}/run ${tests}/${TALK}
            ${QEMU} -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
            -display none -vga std -no-reboot -m ${RAM} ${qemu_args}
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/run/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/run/kernel.log text)
if(SWAP AND (NOT text MATCHES "swap: ready" OR text MATCHES "from unmounted file-system|TLB flush timeout"))
    message(FATAL_ERROR "Swap setup, TLB flush or teardown failed. See ${WORK}/run/kernel.log")
endif()
# A fixed benchmark footprint can fit in RAM once clean cache is reclaimed.
if(SWAP AND NOT BENCHMARK AND NOT text MATCHES "swap: [1-9][0-9]* pages out, [1-9][0-9]* pages in")
    message(FATAL_ERROR "Missing swap I/O. See ${WORK}/run/kernel.log")
endif()
if(text MATCHES "${failure}")
    message(FATAL_ERROR "The kernel log reports a failure:\n${text}")
endif()
