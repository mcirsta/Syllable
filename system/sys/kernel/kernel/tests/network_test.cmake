# Boots a disk image (DISK) that holds an installed Syllable 0.6.7 in QEMU,
# with our KERNEL and the drivers in MODULES as boot modules and five network
# cards, and runs SCRIPT in it. The script pings QEMU's gateway through each
# card in turn.
#
# The image needs the test hook that docs/milestone-1.md describes: its
# start-up script runs test.sh from a CD in the second ATA drive and sends
# the output to the first serial port. The kernel log is therefore on the
# second serial port here.
include(${CMAKE_CURRENT_LIST_DIR}/qemu.cmake)
file(MAKE_DIRECTORY ${WORK}/cd)
configure_file(${SCRIPT} ${WORK}/cd/test.sh COPYONLY)
execute_process(
    COMMAND xorriso -as mkisofs -quiet -R -o ${WORK}/test.iso ${WORK}/cd
    RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not write ${WORK}/test.iso")
endif()

set(cards rtl8139 ne2k_pci pcnet i82559er tulip)
set(hardware "")
set(number 2)
foreach(card IN LISTS cards)
    list(APPEND hardware
        -netdev user,id=net${number}
        -device ${card},netdev=net${number},mac=52:54:00:00:00:0${number})
    math(EXPR number "${number} + 1")
endforeach()

set(log ${WORK}/kernel.log)
set(out ${WORK}/test.out)
file(REMOVE ${log} ${out})
execute_process(
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/run_qemu.sh ${out} "TEST END" ${SECONDS} ${log}
            ${QEMU} -kernel ${KERNEL}
            -initrd "${MODULES}"
            -append "root=/dev/disk/ata/hda/0 debug_port=2 debug_baudrate=115200 debug_plaintext=true"
            -drive file=${DISK},format=raw,if=ide,index=0 -snapshot
            -drive file=${WORK}/test.iso,media=cdrom,if=ide,index=1
            -display none -vga std -serial file:${out}
            -no-reboot -m 512
            ${hardware})
file(READ ${log} text)
if(text MATCHES "[Pp]anic|Lock order:|KASAN: end of report|Sleep check:|Watchdog:|Assertion failure|general protection fault|in the kernel: the thread|Invalid pagefault|already claimed|Killed by signal")
    message(FATAL_ERROR "The kernel log reports a failure:\n${text}")
endif()

file(READ ${out} text)
string(REPLACE "\r" "" text "${text}")
if(NOT text MATCHES "TEST BEGIN")
    message(FATAL_ERROR "The test script did not run. Does the image have the test hook?")
endif()
if(NOT text MATCHES "TEST END")
    message(FATAL_ERROR "The test script did not finish:\n${text}")
endif()
# rtl8139, ne2000, pcnet32, eepro100 and tulip, by the addresses given above
foreach(number 2 3 4 5 6)
    if(NOT text MATCHES "Hardware Address: 52:54:00:00:00:0${number}[^\n]*\nPING[^\n]*\n64 bytes from 10.0.2.2")
        message(FATAL_ERROR "No ping reply through card ${number}:\n${text}")
    endif()
endforeach()
