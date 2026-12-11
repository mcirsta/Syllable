# Starts our own system from the disk that starts by itself (DISK, made by
# tools/make-disk.sh) as a USB stick, with no other disk: Limine loads the
# kernel and the drivers from the stick, and the kernel finds its root by
# the disk's identifier (root=PARTUUID=) once the USB bus has found the
# stick, which is later than the kernel first asks.
# The stick is on a USB 2 controller (EHCI). On QEMU's USB 1 controller
# (UHCI) the system starts as well, but the BIOS reads so slowly there that
# Limine at times fails to read the stick before the kernel is started.
set(tests ${CMAKE_CURRENT_LIST_DIR})
set(failure "[Pp]anic|Lock order:|Assertion failure|Invalid pagefault|already claimed|Killed by signal|Unimplemented system call")
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/start)

execute_process(COMMAND cp --sparse=always ${DISK} ${WORK}/disk.img RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not copy ${DISK}")
endif()
execute_process(
    COMMAND sh ${tests}/image_talk.sh ${WORK}/start ${tests}/talk_stick.sh
            qemu-system-i386 -device usb-ehci,id=ehci
            -drive if=none,id=stick,file=${WORK}/disk.img,format=raw
            -device usb-storage,bus=ehci.0,drive=stick,bootindex=0
            -display none -vga std -no-reboot -m 512
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(READ ${WORK}/start/test.out text)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The start from the stick: ${error}\nThe shell wrote:\n${text}")
endif()
file(READ ${WORK}/start/kernel.log text)
if(text MATCHES "${failure}")
    message(FATAL_ERROR "The start from the stick: the kernel log reports a failure:\n${text}")
endif()
if(NOT text MATCHES "The disk [0-9a-f]+ is /dev/disk/scsi/")
    message(FATAL_ERROR "The start from the stick: the root was not found on a USB disk:\n${text}")
endif()

# the root, which starts 17 MiB into the disk, was written to and is sound
execute_process(COMMAND ${FSCK} -o 17825792 ${WORK}/disk.img
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fsck.afs on the root of the stick after the start:\n${output}")
endif()
