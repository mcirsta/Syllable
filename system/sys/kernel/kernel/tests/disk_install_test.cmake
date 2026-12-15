# Our own system puts itself on a disk: the CD of our image (IMAGE_ROOT, its
# files) is booted in QEMU with an empty disk and a start-up script that
# formats the disk with afs and copies the system to it (disk_install.rc).
# What is on the disk is then read on the build host with afscp (AFSCP) and
# must be what the CD had: the kernel's afs wrote it and the host's read it.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

file(COPY ${IMAGE_ROOT}/ DESTINATION ${WORK}/cd)
configure_file(${tests}/disk_install.rc ${WORK}/cd/etc/rc COPYONLY)
execute_process(
    COMMAND xorriso -as mkisofs -quiet -R -uid 0 -gid 0 -o ${WORK}/cd.iso ${WORK}/cd
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not write ${WORK}/cd.iso")
endif()
execute_process(COMMAND truncate -s 128M ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not make ${WORK}/disk.img")
endif()

execute_process(
    COMMAND sh ${tests}/run_qemu.sh ${WORK}/test.out "the disk is written" 120 ${WORK}/kernel.log
            ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "rootfs=iso9660 root=@boot disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
            -cdrom ${WORK}/cd.iso -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
            -serial file:${WORK}/test.out -display none -vga std -no-reboot -m 512
    ERROR_QUIET)
file(READ ${WORK}/test.out text)
if(NOT text MATCHES "the disk is written")
    message(FATAL_ERROR "The disk was not written. The script wrote:\n${text}")
endif()
file(READ ${WORK}/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "Writing the disk: the kernel log reports a failure:\n${text}")
endif()

execute_process(COMMAND ${FSCK} ${WORK}/disk.img
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.afs on the disk the system wrote:\n${output}")
endif()
execute_process(COMMAND ${AFSCP} ${WORK}/disk.img get / ${WORK}/read
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "afscp could not read the disk:\n${output}")
endif()
execute_process(COMMAND diff -r --no-dereference ${IMAGE_ROOT} ${WORK}/read
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The disk does not hold what the CD had:\n${output}")
endif()
