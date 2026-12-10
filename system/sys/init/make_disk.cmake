# Makes DISK, an image of a disk with our own system on it: the CD of our
# image (IMAGE_ROOT, its files) is booted in QEMU with an empty disk and a
# start-up script that formats the disk with afs and copies the system to it
# (disk_install.rc). Run by the build; WORK keeps the logs.
#
# The kernel and the drivers are not on the disk. To start it:
#   qemu-system-i386 -kernel kernel/kernel.so -initrd "$(cat release_modules.txt)"
#     -append "rootfs=afs root=/dev/disk/ata/hda/raw" -drive file=DISK,format=raw
set(failure "[Pp]anic|Lock order:|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})
file(REMOVE ${DISK})

file(COPY ${IMAGE_ROOT}/ DESTINATION ${WORK}/cd)
configure_file(${CMAKE_CURRENT_LIST_DIR}/disk_install.rc ${WORK}/cd/etc/rc COPYONLY)
execute_process(
    COMMAND xorriso -as mkisofs -quiet -R -o ${WORK}/cd.iso ${WORK}/cd
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not write ${WORK}/cd.iso")
endif()
execute_process(COMMAND truncate -s ${SIZE} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not make ${WORK}/disk.img")
endif()

execute_process(
    COMMAND sh ${RUN_QEMU} ${WORK}/install.out "the disk is written" 120 ${WORK}/kernel.log
            qemu-system-i386 -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "rootfs=iso9660 root=@boot disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true"
            -cdrom ${WORK}/cd.iso -drive file=${WORK}/disk.img,format=raw,if=ide,index=0
            -serial file:${WORK}/install.out -display none -vga std -no-reboot -m 512
    ERROR_QUIET)
file(READ ${WORK}/install.out text)
if(NOT text MATCHES "the disk is written")
    message(FATAL_ERROR "The disk was not written. The script wrote:\n${text}")
endif()
file(READ ${WORK}/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "Writing the disk: the kernel log reports a failure:\n${text}")
endif()
file(RENAME ${WORK}/disk.img ${DISK})
file(REMOVE_RECURSE ${WORK}/cd ${WORK}/cd.iso)
