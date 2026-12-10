# Puts our own system on a disk and starts it from there. Nothing of the
# released Syllable is used.
#
# First the CD of our image (IMAGE_ROOT, its files) is booted with an empty
# disk and a start-up script that formats the disk with afs and copies the
# system to it (own_disk_write.rc). The system is then started from the disk
# twice: the first time files are written, the second time they must be
# there. The kernel and the drivers still come from QEMU, as boot modules.
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/write ${WORK}/first ${WORK}/second)

file(COPY ${IMAGE_ROOT}/ DESTINATION ${WORK}/cd)
configure_file(${tests}/own_disk_write.rc ${WORK}/cd/etc/rc COPYONLY)
execute_process(
    COMMAND xorriso -as mkisofs -quiet -R -o ${WORK}/cd.iso ${WORK}/cd
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not write ${WORK}/cd.iso")
endif()
execute_process(COMMAND truncate -s 128M ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not make ${WORK}/disk.img")
endif()
set(disk -drive file=${WORK}/disk.img,format=raw,if=ide,index=0)
set(rest -display none -vga std -no-reboot -m 512)

execute_process(
    COMMAND sh ${tests}/run_qemu.sh ${WORK}/write/test.out "the disk is written" 120 ${WORK}/write/kernel.log
            qemu-system-i386 -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "rootfs=iso9660 root=@boot disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
            -cdrom ${WORK}/cd.iso ${disk}
            -serial file:${WORK}/write/test.out ${rest})
file(READ ${WORK}/write/test.out text)
if(NOT text MATCHES "the disk is written")
    message(FATAL_ERROR "The disk was not written. The script wrote:\n${text}")
endif()
file(READ ${WORK}/write/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "Writing the disk: the kernel log reports a failure:\n${text}")
endif()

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
