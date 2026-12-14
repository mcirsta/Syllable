# Runs SCRIPT in a guest. The script runs PROGRAM, linked against our musl,
# which uses the Linux-shaped system calls. The output must contain the text
# of the file EXPECT. The files in the list EXTRA, if any, are put beside
# the program, in /test. HARDWARE, if set, is more arguments for QEMU, and
# HOSTS a file that becomes /etc/hosts. DRIVER, if set, is a driver that
# only the root has: it goes in system/drivers/dev/test/ (IMAGE_ROOT only).
# INJECT, if set, is a Python program on the host that starts the guest
# (INJECT RESULT -- command), adds a network card of its own to it and
# checks what the guest does with the frames it sends; its exit status must
# be 0. net_input.py is one.
#
# With IMAGE_ROOT, the files of our own image (kernel/CMakeLists.txt), the
# guest is that image: a CD is written with those files, the test's files
# in /test, and a start-up script /etc/rc that runs SCRIPT with its output
# on the first serial port. Nothing of the released Syllable is used.
#
# With DISK, a disk image that holds an installed Syllable 0.6.7, the guest
# is that system, with our KERNEL and the drivers in MODULES as boot
# modules. The image needs the test hook that docs/milestone-1.md
# describes; see network_test.cmake.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
file(REMOVE_RECURSE ${WORK}/cd)
if(IMAGE_ROOT)
    file(COPY ${IMAGE_ROOT}/ DESTINATION ${WORK}/cd)
    set(files ${WORK}/cd/test)
    file(WRITE ${WORK}/cd/etc/rc "exec > /dev/misc/com/1 2>&1\n. /test/test.sh\n")
    if(HOSTS)
        configure_file(${HOSTS} ${WORK}/cd/etc/hosts COPYONLY)
    endif()
    if(DRIVER)
        file(COPY ${DRIVER} DESTINATION ${WORK}/cd/system/drivers/dev/test)
    endif()
    set(guest -append "rootfs=iso9660 root=@boot disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
              -cdrom ${WORK}/test.iso)
else()
    set(files ${WORK}/cd)
    set(guest -append "root=/dev/disk/ata/hda/0 debug_port=2 debug_baudrate=115200 debug_plaintext=true"
              -drive file=${DISK},format=raw,if=ide,index=0 -snapshot
              -drive file=${WORK}/test.iso,media=cdrom,if=ide,index=1)
endif()
file(MAKE_DIRECTORY ${files})
configure_file(${SCRIPT} ${files}/test.sh COPYONLY)
file(COPY ${PROGRAM} DESTINATION ${files})
if(EXTRA)
    file(COPY ${EXTRA} DESTINATION ${files})
endif()
execute_process(
    COMMAND xorriso -as mkisofs -quiet -R -o ${WORK}/test.iso ${WORK}/cd
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not write ${WORK}/test.iso")
endif()

set(log ${WORK}/kernel.log)
set(out ${WORK}/test.out)
file(REMOVE ${log} ${out})
set(inject "")
if(INJECT)
    find_program(PYTHON3 python3)
    if(NOT PYTHON3)
        message(FATAL_ERROR "${INJECT} needs python3, which is not installed")
    endif()
    set(inject ${PYTHON3} -I ${INJECT} ${WORK}/inject.out --)
endif()
execute_process(
    COMMAND ${inject} sh ${CMAKE_CURRENT_LIST_DIR}/run_qemu.sh ${out} "TEST END" ${SECONDS} ${log}
            ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            ${guest}
            -display none -vga std -serial file:${out}
            -no-reboot -m 512
            ${HARDWARE}
    RESULT_VARIABLE run)
if(INJECT AND NOT run EQUAL 0)
    file(READ ${WORK}/inject.out checks)
    message(FATAL_ERROR "${INJECT} reports a failure:\n${checks}")
endif()
file(READ ${log} text)
if(text MATCHES "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
    message(FATAL_ERROR "The kernel log reports a failure:\n${text}")
endif()

file(READ ${out} text)
string(REPLACE "\r" "" text "${text}")
if(NOT text MATCHES "TEST BEGIN")
    message(FATAL_ERROR "The test script did not run. With DISK: does the image have the test hook?")
endif()
file(READ ${EXPECT} expect)
string(FIND "${text}" "${expect}" pos)
if(pos EQUAL -1)
    message(FATAL_ERROR "The program did not run as expected. Wanted:\n${expect}\nGot:\n${text}")
endif()
