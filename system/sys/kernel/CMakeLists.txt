# Syllable kernel and kernel drivers (i386).
cmake_minimum_required(VERSION 3.25)
project(syllable-kernel LANGUAGES C ASM)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)
# No host run path in what we link: these files run on Syllable.
set(CMAKE_SKIP_RPATH ON)
enable_testing()

# Two builds (owner, 2026-12-12): Release, the default, optimizes with
# -O3; Debug does not optimize at all and keeps everything for GDB. No
# part is built for size. SYLLABLE_OPT holds the options for the
# programs built here with our GCC; the kernel and its drivers get the
# same through CMAKE_C_FLAGS_<type>, and the libraries built with their
# own CMake through their build type.
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Release or Debug" FORCE)
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(SYLLABLE_OPT -O3)
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(SYLLABLE_OPT -O0 -g)
else()
    message(FATAL_ERROR "CMAKE_BUILD_TYPE is ${CMAKE_BUILD_TYPE}: use Release or Debug")
endif()
string(REPLACE ";" " " SYLLABLE_OPT_TEXT "${SYLLABLE_OPT}")
# Without CMake's own -DNDEBUG, which the kernel never had.
foreach(lang C ASM)
    set(CMAKE_${lang}_FLAGS_RELEASE -O3)
    set(CMAKE_${lang}_FLAGS_DEBUG "-O0 -g")
endforeach()
# Debug also checks for undefined behaviour (owner, 2026-12-13): GCC's
# UBSan in trap mode, which needs no run-time library; a failed check is
# an illegal instruction (ud2). The kernel logs it and goes on; a program
# dies of SIGILL. Alignment is not checked: x86 reads unaligned data, and
# the drivers do on purpose. Nor is a shift into the sign bit, as 1 << 31
# in every bitmap: GCC, our only compiler, defines it (its manual, on
# integers); a shift by 32 or more, or by a negative amount, is checked. The kernel, its drivers and our own programs
# and libraries are checked, not the imported ones (musl, bash, toybox,
# zlib, libpng, FreeType), which get SYLLABLE_OPT_TEXT.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(SYLLABLE_UBSAN -fsanitize=undefined -fsanitize-trap=undefined -fno-sanitize=alignment,shift-base)
    string(REPLACE ";" " " SYLLABLE_UBSAN_TEXT "${SYLLABLE_UBSAN}")
    string(APPEND CMAKE_C_FLAGS_DEBUG " ${SYLLABLE_UBSAN_TEXT} -DSYLLABLE_UBSAN")
    list(APPEND SYLLABLE_OPT ${SYLLABLE_UBSAN})
endif()

set(SYS_INCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# The compiler's own freestanding headers (stdarg.h, stddef.h).
execute_process(COMMAND ${CMAKE_C_COMPILER} -m32 -print-file-name=include
                OUTPUT_VARIABLE CC_INCLUDE OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${CMAKE_C_COMPILER} -m32 -march=i686 -mgeneral-regs-only -print-libgcc-file-name
                OUTPUT_VARIABLE LIBGCC OUTPUT_STRIP_TRAILING_WHITESPACE)

# Compiler settings shared by the kernel and its drivers.
option(SYLLABLE_POLL_TIMINGS "Report late poll and select waits at thread exit" OFF)
add_library(kernel_cflags INTERFACE)
if(SYLLABLE_POLL_TIMINGS)
    target_compile_definitions(kernel_cflags INTERFACE SYLLABLE_POLL_TIMINGS)
endif()
target_compile_definitions(kernel_cflags INTERFACE __KERNEL__)
# Macros the Syllable GCC target predefines (gcc config/i386/syllable.h).
target_compile_definitions(kernel_cflags INTERFACE __ATHEOS__ __SYLLABLE__ __INTEL__ _X86_)
target_include_directories(kernel_cflags SYSTEM INTERFACE ${SYS_INCLUDE})
# Our own <linux/...> and <syllable/...> headers, which programs include
# too: what they say about the kernel is said once.
target_include_directories(kernel_cflags SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/headers)
# CMake removes the compiler's own include directory from include lists,
# so it is passed as an option.
target_compile_options(kernel_cflags INTERFACE -isystem ${CC_INCLUDE})
target_compile_options(kernel_cflags INTERFACE
    -m32 -march=i686 -mtune=generic  # one baseline for both userspace profiles
    -ffreestanding -nostdinc    # no host libc, no host headers
    -fno-pic -fno-pie           # kernel is linked at a fixed address
    -fno-stack-protector        # no __stack_chk runtime in the kernel
    -fcf-protection=none        # no CET; the distro compiler enables it by default
    -mgeneral-regs-only         # kernel code must not use FPU/SSE registers
    -fno-strict-aliasing        # kernel C dialect; removal planned later (docs/development-practice.md)
    # As Linux (owner, 2026-12-13): address 0 is mapped in the kernel, so
    # a NULL pointer does not fault and a check after its use must stay;
    # and the old code counts on signed sums that wrap, which GCC at -O3
    # would otherwise take as never overflowing.
    -fno-delete-null-pointer-checks
    -fno-strict-overflow
    -fno-optimize-sibling-calls # from the old Makefile; under investigation, to be removed
    -Wall -Wstrict-prototypes -Wcast-align)
# Nothing in the kernel reads the unwind tables (.eh_frame). A Debug build
# keeps them for GDB.
target_compile_options(kernel_cflags INTERFACE
    $<$<NOT:$<CONFIG:Debug>>:-fno-asynchronous-unwind-tables>)
if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    # The assembly entry code assumes a 4-byte aligned stack. With KASAN,
    # GCC lays out the redzones of stack variables for a frame at a
    # multiple of 8, which it does not make itself: told that a function
    # may be entered at any multiple of 4, it realigns the frames that
    # have them.
    target_compile_options(kernel_cflags INTERFACE -mpreferred-stack-boundary=3 -mincoming-stack-boundary=2)
elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    # The assembly entry code assumes a 4-byte aligned stack.
    target_compile_options(kernel_cflags INTERFACE -mpreferred-stack-boundary=2)
else()
    target_compile_options(kernel_cflags INTERFACE -mstack-alignment=4)
endif()

# KASAN (owner, 2026-12-13): a Debug build checks every memory access of
# the kernel and its drivers against a shadow of the memory
# (kernel/kasan.c), for the kernel's objects and the drivers, not for the
# programs that share the kernel's settings (lib_test).
add_library(kernel_kasan INTERFACE)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    target_compile_definitions(kernel_kasan INTERFACE SYLLABLE_KASAN)
    # The checks of timing and context (kernel/debugcheck.c), and the
    # spinlocks' own assertions (include/kernel/spinlock.h)
    target_compile_definitions(kernel_kasan INTERFACE SYLLABLE_DEBUG_CHECKS DEBUG_SPINLOCKS)
    # And the stack protector, in every function, against the one word
    # __stack_chk_guard (kernel/kasan.c). These come after kernel_cflags'
    # -fno-stack-protector. A stack frame of more than a page is touched a
    # page at a time as it is made, so that an overflow cannot jump over the
    # guard page under a kernel stack.
    target_compile_options(kernel_kasan INTERFACE
        $<$<COMPILE_LANGUAGE:C>:-fstack-protector-all -mstack-protector-guard=global -fstack-clash-protection>)
    # Every access through a call, so that one function sees them all;
    # GCC writes the shadow of stack variables itself.
    set(KASAN_FLAGS
        -fsanitize=kernel-address
        -fasan-shadow-offset=0x70000000
        --param=asan-instrumentation-with-call-threshold=0
        --param=asan-stack=1
        --param=asan-globals=1
        --param=asan-instrument-allocas=1
        --param=asan-kernel-mem-intrinsic-prefix=1
        -fsanitize-address-use-after-scope)
endif()

add_subdirectory(kernel)

# A driver is a non-PIC shared object that needs libkernel.so. This is what
# the -kernel option of the old Syllable GCC produced.
add_library(kernel_module INTERFACE)
target_link_libraries(kernel_module INTERFACE kernel_cflags kernel_kasan kernel_stub ${LIBGCC})
target_link_options(kernel_module INTERFACE
    -m32 -nostdlib
    -Wl,--hash-style=sysv   # the kernel's loader reads .hash only
    -Wl,-Bsymbolic          # a module's own globals win over other modules' (both have "sBus")
    -Wl,--no-undefined      # a missing kernel symbol fails here, not at load time
    -Wl,-z,notext)          # non-PIC code is relocated in place at load time

function(add_kernel_module name)
    add_library(${name} MODULE ${ARGN})
    # All modules go to one directory. Its path must not contain "/drivers/":
    # the kernel takes a boot module's name from the first "/drivers/" in
    # its command line, which starts with the file's path.
    set_target_properties(${name} PROPERTIES PREFIX "" SUFFIX ""
        POSITION_INDEPENDENT_CODE OFF
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/modules)
    target_link_libraries(${name} PRIVATE kernel_module)
    target_compile_options(${name} PRIVATE $<$<COMPILE_LANGUAGE:C>:${KASAN_FLAGS}>)
endfunction()

# Ethernet interface module. Its sources live in the kernel directory and
# use the kernel's internal headers.
add_kernel_module(eth_if kernel/net/eth_interface.c kernel/net/arp.c)
target_link_libraries(eth_if PRIVATE kernel_flags)

# Boot drivers.
add_subdirectory(drivers/bus/pci)
add_subdirectory(drivers/bus/ata)
add_subdirectory(drivers/hcd/ata_pci)
add_subdirectory(fs/afs)
add_subdirectory(fs/iso9660)
add_subdirectory(fs/ramfs)
add_subdirectory(fs/tmpfs)
add_subdirectory(drivers/ps2)
add_subdirectory(drivers/misc/serial)
add_subdirectory(drivers/misc/random)
add_subdirectory(drivers/misc/rtc)
add_subdirectory(drivers/misc/console)
add_subdirectory(drivers/misc/devices)
add_subdirectory(drivers/disk/bios)
add_subdirectory(drivers/graphics/vmware)
add_subdirectory(drivers/keyboard)
add_subdirectory(drivers/misc/ps2aux)
add_subdirectory(drivers/bus/acpi)
add_subdirectory(drivers/cpu/acpi)
add_subdirectory(drivers/bus/usb)
add_subdirectory(drivers/bus/vmbus)
add_subdirectory(drivers/disk/hvs)
add_subdirectory(drivers/hcd/usb_uhci)
add_subdirectory(drivers/hcd/usb_ohci)
add_subdirectory(drivers/hcd/usb_ehci)
add_subdirectory(drivers/hcd/usb_xhci)
add_subdirectory(drivers/input/hv_mouse)
add_subdirectory(drivers/graphics/hv_video)
add_subdirectory(drivers/input/usb_hid)
add_subdirectory(drivers/input/usb_mouse)
add_subdirectory(drivers/disk/usb)
add_subdirectory(drivers/bus/scsi)
add_subdirectory(drivers/net/hvn)
add_subdirectory(drivers/net/rtl8139)
add_subdirectory(drivers/net/ne2000)
add_subdirectory(drivers/net/pcnet32)
add_subdirectory(drivers/net/eepro100)
add_subdirectory(drivers/net/tulip)
add_subdirectory(drivers/sound/es1370)
add_subdirectory(drivers/audio/hda)
add_subdirectory(fs/ext2)
add_subdirectory(fs/fatfs)
add_subdirectory(drivers/net/tun)
add_subdirectory(drivers/disk/ram)
add_subdirectory(drivers/misc/apm)
add_subdirectory(drivers/misc/battery)
add_subdirectory(drivers/misc/lp_printer)
add_subdirectory(drivers/misc/usb_printer)
add_subdirectory(fs/nfs)
add_subdirectory(fs/ntfs)
add_subdirectory(drivers/audio/i8xx)
add_subdirectory(drivers/audio/vt82xx)
add_subdirectory(drivers/bus/agp)
add_subdirectory(drivers/disk/ata)
add_subdirectory(drivers/hcd/agp_gart/ali)
add_subdirectory(drivers/hcd/agp_gart/nvidia)
add_subdirectory(drivers/hcd/agp_gart/sis)
add_subdirectory(drivers/hcd/agp_gart/via)
add_subdirectory(drivers/hcd/usb_uhci_old)
add_subdirectory(drivers/misc/cpia/driver)
add_subdirectory(drivers/misc/w8378x)
add_subdirectory(drivers/net/3c509)
add_subdirectory(drivers/net/3c59x)
add_subdirectory(drivers/net/dl2k)
add_subdirectory(drivers/net/dp83815)
add_subdirectory(drivers/net/nvidia)
add_subdirectory(drivers/net/rtl8169)
add_subdirectory(drivers/net/sis)
add_subdirectory(drivers/net/skge)
add_subdirectory(drivers/net/tg3)
add_subdirectory(drivers/net/via)
add_subdirectory(drivers/sound/emu10k1/src)
add_subdirectory(drivers/sound/es1371)
add_subdirectory(drivers/sound/i810)
add_subdirectory(drivers/sound/maestro)
add_subdirectory(drivers/sound/sbpro)
add_subdirectory(drivers/sound/trident)
add_subdirectory(drivers/sound/via686a)
add_subdirectory(drivers/sound/vt82xx)
add_subdirectory(drivers/sound/ymfpci)
add_subdirectory(drivers/graphics/geforcefx)
add_subdirectory(drivers/graphics/i855)
add_subdirectory(drivers/graphics/mach64)
add_subdirectory(drivers/graphics/mga)
add_subdirectory(drivers/graphics/nvidia)
add_subdirectory(drivers/graphics/radeon)
add_subdirectory(drivers/graphics/riva)
add_subdirectory(drivers/graphics/s3_chrome)
add_subdirectory(drivers/graphics/s3_virge)
add_subdirectory(drivers/graphics/savage)
add_subdirectory(drivers/graphics/sis3xx)
add_subdirectory(drivers/graphics/tdfx)
add_subdirectory(drivers/graphics/trident)

# Inspect the final link, including the host compiler's 32-bit libgcc.
add_test(NAME kernel_instructions_test COMMAND sh
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/kernel_instructions.sh
    ${CMAKE_OBJDUMP} ${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so ${CMAKE_CURRENT_BINARY_DIR}/modules)

# Boot test: kernel.so in QEMU with the modules below as boot modules,
# checked through the serial log.
set(BOOT_MODULES "$<TARGET_FILE:eth_if> /system/drivers/net/if/eth_if")
string(APPEND BOOT_MODULES ",$<TARGET_FILE:pci> /system/drivers/dev/bus/pci")
string(APPEND BOOT_MODULES ",$<TARGET_FILE:ata> /system/drivers/dev/bus/ata")
string(APPEND BOOT_MODULES ",$<TARGET_FILE:ata_pci> /system/drivers/dev/hcd/ata_pci")
string(APPEND BOOT_MODULES ",$<TARGET_FILE:afs> /system/drivers/fs/afs")
add_test(NAME boot_test COMMAND ${CMAKE_COMMAND}
    -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
    "-DMODULES=${BOOT_MODULES}"
    -DLOG=${CMAKE_CURRENT_BINARY_DIR}/boot_test.log
    -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/boot_test.cmake)

# The number of processors. Every test that starts QEMU takes it from
# SYLLABLE_TEST_CPUS in the environment, 2 if it is not set, so that
# SYLLABLE_TEST_CPUS=4 ctest runs them all so (kernel/tests/qemu.cmake);
# the tests named *_smp_test, and image_up_test, have a number of their
# own and always run.
# boot_smp_test: boot_test on four processors, which must all start; the
# kernel finds them in ACPI's MADT (kernel/apic.c).
add_test(NAME boot_smp_test COMMAND ${CMAKE_COMMAND}
    -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
    "-DMODULES=${BOOT_MODULES}"
    -DLOG=${CMAKE_CURRENT_BINARY_DIR}/boot_smp_test.log
    -DCPUS=4
    "-DEXPECT=Processor #3 found"
    -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/boot_test.cmake)

# boot_mp_smp_test: the same without ACPI, as on a machine that has only
# the MP tables, where the kernel finds them. Its processors are four
# packages, as on such machines: SeaBIOS lists only the first processor of
# each in the MP table.
add_test(NAME boot_mp_smp_test COMMAND ${CMAKE_COMMAND}
    -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
    "-DMODULES=${BOOT_MODULES}"
    -DLOG=${CMAKE_CURRENT_BINARY_DIR}/boot_mp_smp_test.log
    -DCPUS=4
    -DSOCKETS=4
    -DARGS=disable_acpi=true
    "-DEXPECT=Processor #3 [^\n]* APIC version"
    -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/boot_test.cmake)

# kasan_test: the Debug kernel makes one bug of each kind that KASAN finds,
# and each must be reported.
# kasan_driver_test, a boot module of this test only, makes bugs in a
# driver. stack_protector_test: a function writes past its array, and the
# stack protector must stop the kernel in it. stack_overflow_test: a thread
# runs off its stack, and the double fault handler must report it.
# area_gap_test: a read past a kernel area must fault on the page after it.
# guard_page_test: a read through a pointer into the guard page under the
# thread's stack must be reported by KASAN and by the page fault handler.
# kasan_smp_test, stack_overflow_smp_test, guard_page_smp_test: the same on
# two processors, where the kernel makes its bugs on the second, so that a
# report, the double fault and the guard page are tried there.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_kernel_module(kasan_driver_test kernel/tests/kasan_driver_test.c)
    add_test(NAME kasan_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES},$<TARGET_FILE:kasan_driver_test> /system/drivers/dev/kasan_driver_test"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/kasan_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/kasan_test.cmake)
    add_test(NAME stack_protector_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES}"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/stack_protector_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -DPARAM=stack_protector_test
        "-DREPORT=Stack protector: a stack frame was overwritten"
        -DFUNCTION=stack_protector_test_overflow
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/panic_test.cmake)
    add_test(NAME stack_overflow_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES}"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/stack_overflow_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -DPARAM=stack_overflow_test
        "-DREPORT=Kernel stack overflow"
        -DFUNCTION=stack_overflow_test_recurse
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/panic_test.cmake)
    add_test(NAME area_gap_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES}"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/area_gap_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -DPARAM=area_gap_test
        "-DREPORT=Invalid pagefault"
        -DFUNCTION=area_gap_test_read
        "-DEND=Invalid pagefault"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/panic_test.cmake)
    add_test(NAME guard_page_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES}"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/guard_page_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -DPARAM=guard_page_test
        "-DREPORT=KASAN: use of the guard page under a kernel stack"
        -DFUNCTION=guard_page_test_read
        "-DEND=The fault is in the guard page under this thread's kernel stack"
        -DKASAN=true
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/panic_test.cmake)
    add_test(NAME kasan_smp_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES},$<TARGET_FILE:kasan_driver_test> /system/drivers/dev/kasan_driver_test"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/kasan_smp_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -DCPUS=2
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/kasan_test.cmake)
    add_test(NAME stack_overflow_smp_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES}"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/stack_overflow_smp_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -DPARAM=stack_overflow_test
        "-DREPORT=Kernel stack overflow"
        -DFUNCTION=stack_overflow_test_recurse
        -DCPUS=2
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/panic_test.cmake)
    add_test(NAME guard_page_smp_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${BOOT_MODULES}"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/guard_page_smp_test.log
        -DDECODE=${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/decode-fault.sh
        -DBUILD=${CMAKE_BINARY_DIR}
        -DPARAM=guard_page_test
        "-DREPORT=KASAN: use of the guard page under a kernel stack"
        -DFUNCTION=guard_page_test_read
        "-DEND=The fault is in the guard page under this thread's kernel stack"
        -DKASAN=true
        -DCPUS=2
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/panic_test.cmake)
endif()

# dma_test, deferred_test, suspend_test, irq_test, vector_test, rwlock_test, semdelete_test: each is a driver that
# tries a part of the kernel when it is started (kernel/tests/NAME.c) and
# writes "NAME: passed" to the log. The kernel has no disk and stops after
# it.
foreach(name dma_test deferred_test suspend_test irq_test vector_test rwlock_test semdelete_test)
    add_kernel_module(${name} kernel/tests/${name}.c)
    add_test(NAME ${name} COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=$<TARGET_FILE:${name}> /system/drivers/dev/${name}"
        -DNAME=${name}
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/${name}.log
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/driver_test.cmake)
endforeach()

# kernel_fault_test: a driver whose kernel threads make a general protection
# fault, a divide error and an invalid instruction (kernel/fault.c
# kernel_fault()): each must be reported and its thread ended, and the rest
# go on. kernel_fault_irq_test: the same driver makes a general protection
# fault in an interrupt handler, where the kernel must stop instead.
add_kernel_module(kernel_fault_test kernel/tests/kernel_fault_test.c)
add_kernel_module(kernel_fault_irq_test kernel/tests/kernel_fault_test.c)
target_compile_definitions(kernel_fault_irq_test PRIVATE FAULT_IN_IRQ)
foreach(name kernel_fault_test kernel_fault_irq_test)
    add_test(NAME ${name} COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=$<TARGET_FILE:${name}> /system/drivers/dev/${name}"
        -DNAME=${name}
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/${name}.log
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/kernel_fault_test.cmake)
endforeach()

# debug_checks_test, Debug only: a driver that does what each check of
# kernel/debugcheck.c is for (a wait with interrupts off and in an interrupt
# handler, a long wait for a lock, a processor with interrupts off), and the
# log must have each report.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_kernel_module(debug_checks_test kernel/tests/debug_checks_test.c)
    add_test(NAME debug_checks_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=$<TARGET_FILE:debug_checks_test> /system/drivers/dev/debug_checks_test"
        -DLOG=${CMAKE_CURRENT_BINARY_DIR}/debug_checks_test.log
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/debug_checks_test.cmake)
endif()

# clock_test: a driver that keeps interrupts off for 200 ms and checks that
# the clock went on meanwhile (kernel/timer.c, the ACPI PM timer); on one
# processor, the one that takes the PIT's interrupts.
add_kernel_module(clock_test kernel/tests/clock_test.c)
add_test(NAME clock_test COMMAND ${CMAKE_COMMAND}
    -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
    "-DMODULES=$<TARGET_FILE:clock_test> /system/drivers/dev/clock_test"
    -DNAME=clock_test
    -DLOG=${CMAKE_CURRENT_BINARY_DIR}/clock_test.log
    -DCPUS=1
    -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/driver_test.cmake)

# The drivers that the tests load as boot modules, with their paths under
# /system/drivers.
#
# hvs comes before ata_pci, which leaves the disks to it that it has opened.
#
# A boot module keeps running once the root is mounted. The file of the same
# path on the root is loaded in its place when that file changes while the
# driver is not in use, unless it is a bus manager. A driver in this list
# must therefore release everything when it is stopped.
set(REBUILT_DRIVERS
    acpi:dev/bus/acpi pci:dev/bus/pci vmbus:dev/bus/vmbus scsi:dev/bus/scsi
    hvs:dev/disk/hvs ata:dev/bus/ata ata_pci:dev/hcd/ata_pci
    afs:fs/afs iso9660:fs/iso9660 ramfs:fs/ramfs tmpfs:fs/tmpfs
    ps2:dev/ps2 serial:dev/misc/serial rtc:dev/misc/rtc random:dev/random
    console:dev/console
    devices:dev/devices bios:dev/disk/bios vmware:dev/graphics/vmware
    usb:dev/bus/usb ext2:fs/ext2 fatfs:fs/fatfs
    acpi_cpu:dev/acpi_cpu usb_uhci:dev/hcd/usb_uhci usb_ohci:dev/hcd/usb_ohci
    usb_ehci:dev/hcd/usb_ehci usb_xhci:dev/hcd/usb_xhci
    hv_mouse:dev/input/hv_mouse hv_video:dev/graphics/hv_video
    usb_hid:dev/input/usb_hid disk/usb:dev/disk/usb
    hvn:dev/net/eth/hvn rtl8139:dev/net/eth/rtl8139 8390:dev/net/eth/8390
    pcnet32:dev/net/eth/pcnet32 eepro100:dev/net/eth/eepro100
    tulip:dev/net/eth/tulip es1370:dev/audio/es1370 hda:dev/audio/hda
    apm:dev/apm battery:dev/battery tun:dev/net/tun lp:dev/printer/lp
    usb_printer:dev/printer/usb_printer ntfs:fs/ntfs eth_if:net/if/eth_if)
set(RELEASE_MODULES "")
foreach(driver ${REBUILT_DRIVERS})
    string(REPLACE ":" ";" driver ${driver})
    list(GET driver 0 name)
    list(GET driver 1 path)
    list(APPEND RELEASE_MODULES
        "${CMAKE_BINARY_DIR}/modules/${name} /system/drivers/${path}")
endforeach()
list(JOIN RELEASE_MODULES "," RELEASE_MODULES)
# for tools/guest-run.sh
file(WRITE ${CMAKE_BINARY_DIR}/release_modules.txt "${RELEASE_MODULES}")

# What the boot loader loads from the disk that starts by itself: what the
# kernel needs to reach its root on any machine (the buses, the IDE, SATA,
# Hyper-V and USB disks, afs) and the keyboards and the screen of the shell. The
# rest is loaded from /system/drivers on the root, when it is first used.
set(BOOT_DRIVERS acpi pci vmbus hvs ata ata_pci usb usb_uhci usb_ohci usb_ehci
    usb_xhci scsi disk/usb usb_hid ps2 console afs)
set(BOOT_MODULES "")
foreach(driver ${REBUILT_DRIVERS})
    string(REPLACE ":" ";" driver ${driver})
    list(GET driver 0 name)
    list(GET driver 1 path)
    if(name IN_LIST BOOT_DRIVERS)
        list(APPEND BOOT_MODULES
            "${CMAKE_BINARY_DIR}/modules/${name} /system/drivers/${path}")
    endif()
endforeach()
list(JOIN BOOT_MODULES "," BOOT_MODULES)
file(WRITE ${CMAKE_BINARY_DIR}/boot_modules.txt "${BOOT_MODULES}")

# usb_timeout_test: a driver that sends USB control messages with time limits
# so short that many end at their limit, through the UHCI, OHCI, EHCI and
# xHCI drivers at once (drivers/bus/usb/usb.c usb_submit_packet_blocked()),
# and checks that each device still answers. The kernel has no disk and stops
# after it; in Debug, KASAN reports a packet that is freed while a controller
# driver still has it.
add_kernel_module(usb_timeout_test kernel/tests/usb_timeout_test.c)
set(USB_TEST_MODULES "")
foreach(driver ${REBUILT_DRIVERS})
    string(REPLACE ":" ";" driver ${driver})
    list(GET driver 0 name)
    list(GET driver 1 path)
    if(name MATCHES "^(acpi|pci|usb|usb_[uoex]hci)$")
        list(APPEND USB_TEST_MODULES
            "${CMAKE_BINARY_DIR}/modules/${name} /system/drivers/${path}")
    endif()
endforeach()
list(APPEND USB_TEST_MODULES
    "$<TARGET_FILE:usb_timeout_test> /system/drivers/dev/usb_timeout_test")
list(JOIN USB_TEST_MODULES "," USB_TEST_MODULES)
add_test(NAME usb_timeout_test COMMAND ${CMAKE_COMMAND}
    -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
    "-DMODULES=${USB_TEST_MODULES}"
    -DLOG=${CMAKE_CURRENT_BINARY_DIR}/usb_timeout_test.log
    -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/usb_timeout_test.cmake)

# usb_queue_test: a driver that sends USB control messages to one device on
# the UHCI controller from four threads at once, and cancels some of them,
# so that the UHCI driver keeps messages waiting for their endpoint
# (drivers/hcd/usb_uhci/usb-uhci.c uhci_start_waiting_urb()). None may be
# refused; in Debug, KASAN reports a packet that is freed while the driver
# still has it.
add_kernel_module(usb_queue_test kernel/tests/usb_queue_test.c)
set(USB_QUEUE_TEST_MODULES "")
foreach(driver ${REBUILT_DRIVERS})
    string(REPLACE ":" ";" driver ${driver})
    list(GET driver 0 name)
    list(GET driver 1 path)
    if(name MATCHES "^(acpi|pci|usb|usb_uhci)$")
        list(APPEND USB_QUEUE_TEST_MODULES
            "${CMAKE_BINARY_DIR}/modules/${name} /system/drivers/${path}")
    endif()
endforeach()
list(APPEND USB_QUEUE_TEST_MODULES
    "$<TARGET_FILE:usb_queue_test> /system/drivers/dev/usb_queue_test")
list(JOIN USB_QUEUE_TEST_MODULES "," USB_QUEUE_TEST_MODULES)
add_test(NAME usb_queue_test COMMAND ${CMAKE_COMMAND}
    -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
    "-DMODULES=${USB_QUEUE_TEST_MODULES}"
    -DLOG=${CMAKE_CURRENT_BINARY_DIR}/usb_queue_test.log
    -P ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/usb_queue_test.cmake)

# Programs linked against our musl (github.com/mcirsta/musl, installed
# under MUSL_PREFIX) use the Linux system calls. They are built with
# our GCC for i386-linux-musl (SYLLABLE_GCC_PREFIX, from
# tools/build-gcc.sh), which was built against that musl. They are tested on
# an image of our own, which needs bash and toybox (SYLLABLE_BASH_SOURCE
# and SYLLABLE_TOYBOX_SOURCE, from tools/fetch-bash.sh and
# tools/fetch-toybox.sh), the libraries of SYLLABLE_LIBS_SOURCE
# (tools/fetch-libs.sh) and the time-zone database of
# SYLLABLE_TZDATA_SOURCE (tools/fetch-tzdata.sh): a CD with the image and,
# in /test, the program.
# add_musl_test(name) builds kernel/tests/<name>.c; <name>_test.sh runs it
# as the start-up script of that CD and the output must contain the text of
# <name>_test.expect.
# Both profiles use i386-linux-musl. The compiler defaults and its runtime
# libraries differ. Sub-builds cache their compilers, so never switch a
# configured tree to another profile.
set(SYLLABLE_CPU "sse2" CACHE STRING "32-bit userspace CPU profile")
set_property(CACHE SYLLABLE_CPU PROPERTY STRINGS i686 sse2)
if(NOT SYLLABLE_CPU MATCHES "^(i686|sse2)$")
    message(FATAL_ERROR "SYLLABLE_CPU must be i686 or sse2")
endif()
if(DEFINED BUILD_TREE_CPU AND NOT BUILD_TREE_CPU STREQUAL SYLLABLE_CPU)
    message(FATAL_ERROR "This build tree is for ${BUILD_TREE_CPU}. Use a separate build directory for ${SYLLABLE_CPU}.")
endif()
set(SYLLABLE_BASH_SOURCE "" CACHE PATH "Patched bash source, from tools/fetch-bash.sh")
set(SYLLABLE_TOYBOX_SOURCE "" CACHE PATH "toybox source, from tools/fetch-toybox.sh")
set(SYLLABLE_LIBS_SOURCE "" CACHE PATH "zlib, libpng, FreeType and libjpeg-turbo source, from tools/fetch-libs.sh")
set(SYLLABLE_TZDATA_SOURCE "" CACHE PATH "The time-zone database, from tools/fetch-tzdata.sh")
set(SYLLABLE_TOOLCHAINS "" CACHE PATH "Directory given to build-musl.sh and build-gcc.sh")
if(DEFINED CACHE{MUSL_PREFIX} OR DEFINED CACHE{SYLLABLE_GCC_PREFIX})
    message(FATAL_ERROR "Use a fresh build directory with -DSYLLABLE_TOOLCHAINS=DIR and -DSYLLABLE_CPU=i686 or sse2")
endif()
if(SYLLABLE_TOOLCHAINS)
    set(profile_dir "${SYLLABLE_TOOLCHAINS}/${SYLLABLE_CPU}")
    set(MUSL_PREFIX "${profile_dir}/musl-i386")
    set(SYLLABLE_GCC_PREFIX "${profile_dir}/gcc-i386")
    foreach(prefix IN ITEMS "${MUSL_PREFIX}" "${SYLLABLE_GCC_PREFIX}")
        if(NOT EXISTS "${prefix}/syllable-cpu")
            message(FATAL_ERROR "Missing ${SYLLABLE_CPU} toolchain in ${prefix}. See docs/cpu-builds.md")
        endif()
        file(STRINGS "${prefix}/syllable-cpu" profile)
        if(NOT profile STREQUAL SYLLABLE_CPU)
            message(FATAL_ERROR "Expected ${SYLLABLE_CPU} in ${prefix}, found ${profile}")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${prefix}/syllable-cpu")
    endforeach()
    if(NOT (SYLLABLE_BASH_SOURCE AND SYLLABLE_TOYBOX_SOURCE AND SYLLABLE_LIBS_SOURCE AND SYLLABLE_TZDATA_SOURCE))
        message(FATAL_ERROR "The desktop build needs bash, toybox, libraries and tzdata. See docs/cpu-builds.md")
    endif()
    set(SYLLABLE_USERLAND yes)
    # the build host's compiler of time zones, of its tzdata package
    find_program(ZIC zic PATHS /usr/sbin REQUIRED)
    # The compiler finds its musl where it was built against it: that has
    # to be the musl in MUSL_PREFIX.
    execute_process(COMMAND ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-gcc -print-sysroot
        OUTPUT_VARIABLE gcc_sysroot OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    file(REAL_PATH "${gcc_sysroot}" gcc_sysroot)
    file(REAL_PATH "${MUSL_PREFIX}" musl_prefix)
    if(NOT gcc_sysroot STREQUAL musl_prefix)
        message(FATAL_ERROR "${SYLLABLE_GCC_PREFIX} was built against the musl in ${gcc_sysroot}, not in MUSL_PREFIX (${musl_prefix})")
    endif()
    # Check what both drivers actually emit by default, including after
    # restoring a compiler cache. Both targets must still use the i386 ABI.
    set(drivers gcc g++)
    set(languages c c++)
    foreach(driver lang IN ZIP_LISTS drivers languages)
        set(compiler "${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-${driver}")
        execute_process(COMMAND "${compiler}" -x ${lang} -dM -E /dev/null
            OUTPUT_VARIABLE macros COMMAND_ERROR_IS_FATAL ANY)
        if(NOT macros MATCHES "#define __i386__ " OR
           (SYLLABLE_CPU STREQUAL "i686" AND
            (NOT macros MATCHES "#define __i686__ " OR macros MATCHES "#define __(MMX|SSE|SSE2)__ ")) OR
           (SYLLABLE_CPU STREQUAL "sse2" AND NOT macros MATCHES "#define __SSE2__ "))
            message(FATAL_ERROR "${compiler} does not target 32-bit ${SYLLABLE_CPU}")
        endif()
    endforeach()
    set(BUILD_TREE_CPU "${SYLLABLE_CPU}" CACHE INTERNAL "CPU profile of the configured sub-builds")
    message(STATUS "Syllable userspace: ${SYLLABLE_CPU} (${profile_dir})")
endif()
set(SYLLABLE_IMAGE_ROOT ${CMAKE_CURRENT_BINARY_DIR}/image/root)
# Our own <linux/...> headers, which musl's include.
set(SYLLABLE_KERNEL_HEADERS ${CMAKE_CURRENT_SOURCE_DIR}/headers)
# The programs that commands of this file compile depend on them: the kernel
# would write past the end of a structure that has grown since a program was
# built. Bash and toybox do not: they are long to build.
file(GLOB_RECURSE SYLLABLE_HEADER_FILES CONFIGURE_DEPENDS ${SYLLABLE_KERNEL_HEADERS}/*.h)
# SYLLABLE_CC builds programs linked with libc.so, which musl's loader
# starts, and shared libraries; a program that is not position independent
# also needs SYLLABLE_NO_PIE, for user programs live from 0x80000000.
# MUSL_CC builds static programs. SYLLABLE_CXX is the same for C++.
set(SYLLABLE_GCC ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-gcc)
set(SYLLABLE_CC ${SYLLABLE_GCC} -isystem ${SYLLABLE_KERNEL_HEADERS})
set(SYLLABLE_NO_PIE -no-pie -Wl,-Ttext-segment=0x80000000)
set(MUSL_CC ${SYLLABLE_CC} -static ${SYLLABLE_NO_PIE})
set(SYLLABLE_CXX ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-g++ -static
    ${SYLLABLE_NO_PIE} -isystem ${SYLLABLE_KERNEL_HEADERS})
# SYLLABLE_CXX_DYNAMIC builds C++ programs linked with the shared libraries:
# libc.so, libstdc++.so.6, libgcc_s.so.1 and libsyllable.so.8.
set(SYLLABLE_CXX_DYNAMIC ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-g++ -pie -fPIE
    -isystem ${SYLLABLE_KERNEL_HEADERS})
set(SYLLABLE_STRIP ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-strip)
# MUSL_TEST_EXPECT, if set, names another test whose .expect file is used.
# MUSL_TEST_HARDWARE is more arguments for QEMU and MUSL_TEST_HOSTS a file
# for /etc/hosts. MUSL_TEST_DRIVER is a driver that only the root has.
# MUSL_TEST_INJECT is a host program that sends the guest frames
# (musl_test.cmake). <name>_test.kernel, if there is one, has lines that the
# kernel log must have.
function(add_musl_program_test name program)
    set(tests ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests)
    set(test ${name}_test)
    set(cpus "")
    if(MUSL_TEST_CPUS)
        set(test ${name}_smp_test)
        set(cpus -DCPUS=${MUSL_TEST_CPUS})
    endif()
    if(MUSL_TEST_VARIANT)
        set(test ${name}_${MUSL_TEST_VARIANT}_test)
    endif()
    set(expect ${name})
    if(MUSL_TEST_EXPECT)
        set(expect ${MUSL_TEST_EXPECT})
    endif()
    set(kernel_expect "")
    if(EXISTS ${tests}/${expect}_test.kernel)
        set(kernel_expect -DKERNEL_EXPECT=${tests}/${expect}_test.kernel)
    endif()
    add_test(NAME ${test} COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DIMAGE_ROOT=${SYLLABLE_IMAGE_ROOT} ${cpus} ${kernel_expect}
        -DSCRIPT=${tests}/${name}_test.sh
        -DEXPECT=${tests}/${expect}_test.expect
        -DPROGRAM=${program}
        "-DEXTRA=${ARGN}"
        "-DHARDWARE=${MUSL_TEST_HARDWARE}"
        "-DCPU_MODEL=${MUSL_TEST_CPU_MODEL}"
        "-DHOSTS=${MUSL_TEST_HOSTS}"
        "-DDRIVER=${MUSL_TEST_DRIVER}"
        "-DINJECT=${MUSL_TEST_INJECT}"
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${test}
        -DSECONDS=150
        -P ${tests}/musl_test.cmake)
endfunction()
function(add_musl_test name)
    set(tests ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests)
    set(program ${CMAKE_CURRENT_BINARY_DIR}/${name}_test/${name})
    add_custom_command(OUTPUT ${program}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/${name}_test
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${program} ${tests}/${name}.c
        DEPENDS ${tests}/${name}.c ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(${name} ALL DEPENDS ${program})
    add_musl_program_test(${name} ${program})
endfunction()
if(SYLLABLE_USERLAND)
    add_musl_test(hello)
    add_musl_test(files)
    # what a normal user may do to files (kernel/vfs/vfs.c check_access())
    add_musl_test(permissions)
    add_musl_test(processes)
    add_musl_test(signals)
    add_musl_test(cpu_state)
    # musl reads AT_HWCAP on two paths: static startup and the ELF loader.
    set(tests ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests)
    set(cpu_dynamic ${CMAKE_CURRENT_BINARY_DIR}/cpu_state_dynamic_test/cpu_state)
    add_custom_command(OUTPUT ${cpu_dynamic}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/cpu_state_dynamic_test
        COMMAND ${SYLLABLE_CC} -fPIE -pie ${SYLLABLE_OPT} -Wall -o ${cpu_dynamic} ${tests}/cpu_state.c
        DEPENDS ${tests}/cpu_state.c ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(cpu_state_dynamic ALL DEPENDS ${cpu_dynamic})
    set(MUSL_TEST_VARIANT dynamic)
    add_musl_program_test(cpu_state ${cpu_dynamic})
    unset(MUSL_TEST_VARIANT)
    if(SYLLABLE_CPU STREQUAL "i686")
        # x87 alone, MMX/FXSAVE without SSE, and SSE without SSE2.
        set(MUSL_TEST_CPUS 1)
        foreach(model IN ITEMS x87 pentium2 pentium3)
            set(MUSL_TEST_VARIANT ${model})
            set(MUSL_TEST_CPU_MODEL ${model})
            if(model STREQUAL "x87")
                set(MUSL_TEST_CPU_MODEL pentium2,mmx=off,fxsr=off)
            endif()
            add_musl_program_test(cpu_state ${CMAKE_CURRENT_BINARY_DIR}/cpu_state_test/cpu_state)
        endforeach()
        unset(MUSL_TEST_CPU_MODEL)
        unset(MUSL_TEST_VARIANT)
        unset(MUSL_TEST_CPUS)
    endif()
    # cpu_time_test: the processor time of a busy program goes on
    add_musl_test(cpu_time)
    add_musl_test(pty)
    add_musl_test(poll)
    add_musl_test(memory)
    # cow_race_test: a page of a file that a program has changed is not given
    # to another one, with both at work on two processors
    add_musl_test(cow_race)
    add_musl_test(threads)
    # threads_smp_test: the same on four processors, at the same time
    set(MUSL_TEST_CPUS 4)
    add_musl_program_test(threads ${CMAKE_CURRENT_BINARY_DIR}/threads_test/threads)
    unset(MUSL_TEST_CPUS)
    # children killed just as they go to sleep in a system call
    # (kernel/schedule.c signal_came_before_wait())
    add_musl_test(kill_wait)
    # two threads open a node of a driver that only the root has, the
    # second while the first loads the driver (kernel/vfs/dev.c);
    # driver_load_smp_test: the same on four processors
    add_kernel_module(driver_load_slow kernel/tests/driver_load_slow.c)
    set(MUSL_TEST_DRIVER $<TARGET_FILE:driver_load_slow>)
    add_musl_test(driver_load)
    set(MUSL_TEST_CPUS 4)
    add_musl_program_test(driver_load ${CMAKE_CURRENT_BINARY_DIR}/driver_load_test/driver_load)
    unset(MUSL_TEST_CPUS)
    # devfs's own mkdir, rmdir, listing and opens at the same time as a
    # driver that makes and deletes nodes in the same directory
    # (kernel/vfs/dev.c); devfs_smp_test: the same on four processors
    add_kernel_module(devfs_churn kernel/tests/devfs_churn.c)
    set(MUSL_TEST_DRIVER $<TARGET_FILE:devfs_churn>)
    add_musl_test(devfs)
    set(MUSL_TEST_CPUS 4)
    add_musl_program_test(devfs ${CMAKE_CURRENT_BINARY_DIR}/devfs_test/devfs)
    unset(MUSL_TEST_CPUS)
    unset(MUSL_TEST_DRIVER)
    add_musl_test(spawn)
    add_musl_test(sockets)
    add_musl_test(locals)
    # Syllable's own calls: message ports and areas
    add_musl_test(ports)
    foreach(name memory ports)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}_test/${name}
            APPEND DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/access_fault.h)
    endforeach()
    # node monitors, volumes, the system, threads and PCI
    add_musl_test(syllable_info)
    # the names and priorities of threads, with Linux's calls
    add_musl_test(thread_names)
    # opening the tray of a second CD drive. Its disc is the kernel's file,
    # no file system: a disc of the system would be taken for the one to
    # start from.
    set(MUSL_TEST_HARDWARE -drive
        file=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so,media=cdrom,if=ide,index=3)
    add_musl_test(cdrom_eject)
    unset(MUSL_TEST_HARDWARE)
    # fat_names_test: a FAT disk with long names longer in UTF-8 than
    # readdir()'s 255 bytes (kernel/tests/make_fat_names.sh): each file is
    # listed, by its short name when the long one does not fit, opened and
    # removed (fs/fatfs/dir.c _next_dirent_()).
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fat_names.img
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/make_fat_names.sh
            ${CMAKE_CURRENT_BINARY_DIR}/fat_names.img
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/make_fat_names.sh)
    add_custom_target(fat_names_image ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/fat_names.img)
    set(MUSL_TEST_HARDWARE -drive
        file=${CMAKE_CURRENT_BINARY_DIR}/fat_names.img,format=raw,if=ide,index=3,snapshot=on)
    add_musl_program_test(fat_names ${SYLLABLE_IMAGE_ROOT}/bin/ls)
    # force_unmount_test: on the same disk, a forced unmount with a file
    # open, and with a current directory in the volume that is left while
    # the driver unmounts (kernel/vfs/inode.c sys_unmount())
    add_musl_test(force_unmount)
    unset(MUSL_TEST_HARDWARE)
    # fsync_error_test: fsync() and fdatasync() on a FAT disk of which QEMU
    # fails every write (kernel/tests/fsync_error.blkdebug): EIO, once for
    # each file open at the time, also for a write the cache did in the
    # background (kernel/bcache.c, kernel/vfs/vfs.c sys_fsync()). QEMU also
    # fails every flush of a disk's cache after a failed write, so this disk
    # has no cache, which the IDE driver then does not flush.
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fsync_error.img
        COMMAND ${CMAKE_COMMAND} -E rm -f ${CMAKE_CURRENT_BINARY_DIR}/fsync_error.img
        COMMAND mkfs.fat -C ${CMAKE_CURRENT_BINARY_DIR}/fsync_error.img 4096
        VERBATIM)
    add_custom_target(fsync_error_image ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/fsync_error.img)
    set(MUSL_TEST_HARDWARE -drive
        file=blkdebug:${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/fsync_error.blkdebug:${CMAKE_CURRENT_BINARY_DIR}/fsync_error.img,format=raw,if=ide,index=3,cache.writeback=off)
    add_musl_test(fsync_error)
    # bios_writev_test: the BIOS disk driver writes a writev() of more than
    # its buffer whole (drivers/disk/bios/bdd.c), on an empty floppy.
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/bios_writev.img
        COMMAND ${CMAKE_COMMAND} -E rm -f ${CMAKE_CURRENT_BINARY_DIR}/bios_writev.img
        COMMAND truncate -s 1440K ${CMAKE_CURRENT_BINARY_DIR}/bios_writev.img
        VERBATIM)
    add_custom_target(bios_writev_image ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/bios_writev.img)
    set(MUSL_TEST_HARDWARE -drive
        file=${CMAKE_CURRENT_BINARY_DIR}/bios_writev.img,format=raw,if=floppy,index=0)
    add_musl_test(bios_writev)
    # fsync_flush_error_test: fsync() tells the disk to write its own cache,
    # and answers EIO when that fails (kernel/tests/fsync_flush_error.blkdebug,
    # kernel/bcache.c flush_device_cache(), the IDE driver's FLUSH CACHE)
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error.img
        COMMAND ${CMAKE_COMMAND} -E rm -f ${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error.img
        COMMAND mkfs.fat -C ${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error.img 4096
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error.img ${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error_usb.img
        VERBATIM)
    add_custom_target(fsync_flush_error_image ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error.img)
    set(MUSL_TEST_HARDWARE -drive
        file=blkdebug:${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/fsync_flush_error.blkdebug:${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error.img,format=raw,if=ide,index=3
        -usb -device usb-ehci,id=ehci
        -drive if=none,id=stick,file=blkdebug:${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/fsync_flush_error.blkdebug:${CMAKE_CURRENT_BINARY_DIR}/fsync_flush_error_usb.img,format=raw
        -device usb-storage,bus=ehci.0,drive=stick)
    add_musl_program_test(fsync_flush_error ${SYLLABLE_IMAGE_ROOT}/bin/ls)
    unset(MUSL_TEST_HARDWARE)
    # sethostname() and the node name of uname()
    add_musl_test(hostname)
    # two sockets on one port, each tied to another card (kernel/net/udp.c):
    # two cards on one QEMU hub; rtl8139 takes one card
    set(MUSL_TEST_HARDWARE -netdev hubport,id=card0,hubid=0 -device rtl8139,netdev=card0
        -netdev hubport,id=card1,hubid=0 -device pcnet,netdev=card1)
    add_musl_test(udp_cards)
    unset(MUSL_TEST_HARDWARE)
    # fcntl() locks that wait (kernel/vfs/flock.c)
    add_musl_test(file_locks)
    # SIOCDELRT and the gateway (kernel/net/route.c), with a card on a hub
    set(MUSL_TEST_HARDWARE -netdev hubport,id=card0,hubid=0 -device rtl8139,netdev=card0)
    add_musl_test(routes)
    unset(MUSL_TEST_HARDWARE)
    # with a network card; QEMU answers for the web server
    set(MUSL_TEST_HARDWARE -netdev
        "user,id=net0,guestfwd=tcp:10.0.2.100:80-cmd:sh ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/internet_http.sh"
        -device rtl8139,netdev=net0)
    set(MUSL_TEST_HOSTS ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/internet_hosts)
    add_musl_test(internet)
    # dhcpc of the image, with QEMU's DHCP server
    add_musl_program_test(dhcp ${SYLLABLE_IMAGE_ROOT}/sbin/dhcpc)
    unset(MUSL_TEST_HOSTS)
    # hardware_test: the network cards, the USB controllers with a mouse and
    # a stick, and the sound cards that QEMU has, all at once
    set(MUSL_TEST_HARDWARE
        -usb -device usb-ehci,id=ehci -device pci-ohci,id=ohci
        -device usb-mouse,bus=usb-bus.0
        -drive if=none,id=stick,file=${CMAKE_CURRENT_BINARY_DIR}/fat_names.img,format=raw,snapshot=on
        -device usb-storage,bus=ehci.0,drive=stick
        -audiodev none,id=audio -device ES1370,audiodev=audio
        -device intel-hda -device hda-duplex,audiodev=audio)
    foreach(card rtl8139 ne2k_pci pcnet i82559er tulip)
        list(APPEND MUSL_TEST_HARDWARE -netdev
            "user,id=${card},guestfwd=tcp:10.0.2.100:80-cmd:sh ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/internet_http.sh ${card}"
            -device ${card},netdev=${card})
    endforeach()
    add_musl_program_test(hardware ${SYLLABLE_IMAGE_ROOT}/bin/toybox)
    unset(MUSL_TEST_HARDWARE)
    # frames whose lengths lie, sent from the host (kernel/net/): the guest
    # drops them and still answers ARP, a ping and a datagram
    # its only network card is the injector's: rtl8139 takes one card
    set(MUSL_TEST_INJECT ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/net_input.py)
    add_musl_program_test(net_input ${SYLLABLE_IMAGE_ROOT}/bin/nc)
    # dhcpc with a DHCP server on the host that follows a script
    set(MUSL_TEST_INJECT ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/dhcp_server.py)
    add_musl_test(dhcp_lease)
    unset(MUSL_TEST_INJECT)
    # ARP answers while the card's address goes away (kernel/net/arp.c)
    set(MUSL_TEST_INJECT ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests/arp_answer.py)
    add_musl_test(arp_expire)
    unset(MUSL_TEST_INJECT)

    # C++, with the C++ library of our GCC for i386-linux-musl
    set(tests ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests)
    set(cxx ${CMAKE_CURRENT_BINARY_DIR}/cxx_test/cxx)
    add_custom_command(OUTPUT ${cxx}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/cxx_test
        COMMAND ${SYLLABLE_CXX} ${SYLLABLE_OPT} -Wall -o ${cxx} ${tests}/cxx.cpp
        DEPENDS ${tests}/cxx.cpp ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-g++ ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(cxx ALL DEPENDS ${cxx})
    add_musl_program_test(cxx ${cxx})
    set(cxx_dynamic ${CMAKE_CURRENT_BINARY_DIR}/cxx_dynamic_test/cxx)
    add_custom_command(OUTPUT ${cxx_dynamic}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/cxx_dynamic_test
        COMMAND ${SYLLABLE_CXX_DYNAMIC} ${SYLLABLE_OPT} -Wall -o ${cxx_dynamic} ${tests}/cxx.cpp
        DEPENDS ${tests}/cxx.cpp ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-g++
                ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(cxx_dynamic ALL DEPENDS ${cxx_dynamic})
    set(MUSL_TEST_VARIANT dynamic)
    add_musl_program_test(cxx ${cxx_dynamic})
    if(SYLLABLE_CPU STREQUAL "i686")
        set(MUSL_TEST_VARIANT dynamic_x87)
        set(MUSL_TEST_CPU_MODEL pentium2,mmx=off,fxsr=off)
        set(MUSL_TEST_CPUS 1)
        add_musl_program_test(cxx ${cxx_dynamic})
        unset(MUSL_TEST_CPU_MODEL)
        unset(MUSL_TEST_CPUS)
    endif()
    unset(MUSL_TEST_VARIANT)

    # hello.c again, as a static position-independent program.
    set(tests ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests)
    set(hello_pie ${CMAKE_CURRENT_BINARY_DIR}/hello_pie_test/hello_pie)
    add_custom_command(OUTPUT ${hello_pie}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/hello_pie_test
        COMMAND ${SYLLABLE_CC} -static-pie -fPIE ${SYLLABLE_OPT} -Wall -o ${hello_pie} ${tests}/hello.c
        DEPENDS ${tests}/hello.c ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(hello_pie ALL DEPENDS ${hello_pie})
    add_musl_program_test(hello_pie ${hello_pie})

    # The same with dynamic linking: a program that musl's loader starts,
    # and shared libraries. The loader is musl's libc.so, which our image
    # has in /lib.
    set(dynamic ${CMAKE_CURRENT_BINARY_DIR}/dynamic_test)
    add_custom_command(OUTPUT ${dynamic}/dynamic ${dynamic}/dynamic_pie
                              ${dynamic}/libdynamic_lib.so ${dynamic}/dynamic_plugin.so
        COMMAND ${CMAKE_COMMAND} -E make_directory ${dynamic}
        COMMAND ${SYLLABLE_CC} ${SYLLABLE_OPT} -Wall -shared -fPIC -o ${dynamic}/libdynamic_lib.so ${tests}/dynamic_lib.c
        COMMAND ${SYLLABLE_CC} ${SYLLABLE_OPT} -Wall -shared -fPIC -o ${dynamic}/dynamic_plugin.so ${tests}/dynamic_plugin.c
        COMMAND ${SYLLABLE_CC} ${SYLLABLE_NO_PIE} ${SYLLABLE_OPT} -Wall -rdynamic -o ${dynamic}/dynamic ${tests}/dynamic.c
                -L${dynamic} -ldynamic_lib
        COMMAND ${SYLLABLE_CC} ${SYLLABLE_OPT} -Wall -pie -fPIE -rdynamic -o ${dynamic}/dynamic_pie ${tests}/dynamic.c
                -L${dynamic} -ldynamic_lib
        DEPENDS ${tests}/dynamic.c ${tests}/dynamic_lib.c ${tests}/dynamic_plugin.c
                ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(dynamic ALL DEPENDS ${dynamic}/dynamic)
    add_musl_program_test(dynamic ${dynamic}/dynamic
        ${dynamic}/libdynamic_lib.so ${dynamic}/dynamic_plugin.so)
    # The same program built position independent.
    set(MUSL_TEST_EXPECT dynamic)
    add_musl_program_test(dynamic_pie ${dynamic}/dynamic_pie
        ${dynamic}/libdynamic_lib.so ${dynamic}/dynamic_plugin.so)
    unset(MUSL_TEST_EXPECT)
endif()

# zlib, libpng, FreeType and libjpeg-turbo from upstream
# (tools/fetch-libs.sh), for the application server and libsyllable, which
# draw text and pictures with them.
# Each is built with its own CMake and our GCC, as a shared library, into
# SYLLABLE_LIBS (include, lib); the image has them in /usr/lib, one copy
# for every program that uses them (owner, 2026-12-15). FreeType reads
# compressed fonts with zlib and fonts with pictures in them with libpng;
# the rest it can use (HarfBuzz, Brotli, bzip2) is left out. Of
# libjpeg-turbo only libjpeg is built, with its assembler code (nasm).
if(SYLLABLE_USERLAND)
    set(SYLLABLE_LIBS ${CMAKE_CURRENT_BINARY_DIR}/libs)
    set(libs_build ${CMAKE_CURRENT_BINARY_DIR}/libs-build)
    set(libs_toolchain ${libs_build}/i386-linux-musl.cmake)
    file(MAKE_DIRECTORY ${libs_build})
    file(WRITE ${libs_toolchain}.new
        "set(CMAKE_SYSTEM_NAME Linux)\n"
        "set(CMAKE_SYSTEM_PROCESSOR i386)\n"
        "set(CMAKE_C_COMPILER ${SYLLABLE_GCC})\n"
        "set(CMAKE_C_FLAGS_INIT \"-isystem ${SYLLABLE_KERNEL_HEADERS}\")\n"
        "set(CMAKE_CXX_COMPILER ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-g++)\n"
        "set(CMAKE_CXX_FLAGS_INIT \"-isystem ${SYLLABLE_KERNEL_HEADERS}\")\n"
        "set(CMAKE_FIND_ROOT_PATH ${SYLLABLE_LIBS} ${MUSL_PREFIX})\n"
        "set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)\n"
        "set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)\n"
        "set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)\n"
        "set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)\n")
    file(COPY_FILE ${libs_toolchain}.new ${libs_toolchain} ONLY_IF_DIFFERENT)
    # add_library_port(name stamp dir option...) builds the source in
    # SYLLABLE_LIBS_SOURCE/dir and installs it; stamp is a file the
    # install makes, and libs_depends what it needs first. The libraries
    # have the same names in a Debug build: libpng and FreeType would add
    # a "d".
    function(add_library_port name stamp dir)
        set(source ${SYLLABLE_LIBS_SOURCE}/${dir})
        if(name STREQUAL "libjpeg")
            # Patch a private copy. Both profiles share the upstream source.
            set(patch ${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/libjpeg-cpu.patch)
            set(source ${libs_build}/jpeg-source)
            add_custom_command(OUTPUT ${source}/patched
                COMMAND ${CMAKE_COMMAND} -E copy_directory ${SYLLABLE_LIBS_SOURCE}/${dir} ${source}
                COMMAND patch --batch -d ${source} -p1 -i ${patch}
                COMMAND ${CMAKE_COMMAND} -E touch ${source}/patched
                DEPENDS ${patch} ${SYLLABLE_LIBS_SOURCE}/${dir}/simd/jsimd.c
                    ${SYLLABLE_LIBS_SOURCE}/${dir}/simd/CMakeLists.txt
                VERBATIM)
            list(APPEND libs_depends ${source}/patched)
        endif()
        add_custom_command(OUTPUT ${stamp}
            COMMAND ${CMAKE_COMMAND} -E rm -rf ${libs_build}/${name}
            COMMAND sh -c "${CMAKE_COMMAND} -S ${source} -B ${libs_build}/${name} -G Ninja -DCMAKE_TOOLCHAIN_FILE=${libs_toolchain} -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} -DCMAKE_INSTALL_PREFIX=${SYLLABLE_LIBS} -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=ON $* > ${libs_build}/${name}.log 2>&1 && ${CMAKE_COMMAND} --build ${libs_build}/${name} >> ${libs_build}/${name}.log 2>&1 && ${CMAKE_COMMAND} --install ${libs_build}/${name} >> ${libs_build}/${name}.log 2>&1" options ${ARGN}
            DEPENDS ${libs_toolchain} ${libs_depends} ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC}
            COMMENT "Building ${name} against musl (log: ${libs_build}/${name}.log)"
            VERBATIM)
        add_custom_target(${name} ALL DEPENDS ${stamp})
    endfunction()
    set(libs_depends "")
    set(zlib_so ${SYLLABLE_LIBS}/lib/libz.so.1)
    set(libpng_so ${SYLLABLE_LIBS}/lib/libpng16.so.16)
    set(freetype_so ${SYLLABLE_LIBS}/lib/libfreetype.so.6)
    set(libjpeg_so ${SYLLABLE_LIBS}/lib/libjpeg.so.62)
    add_library_port(zlib ${zlib_so} zlib-1.4
        -DZLIB_BUILD_STATIC=OFF -DZLIB_BUILD_TESTING=OFF)
    add_library_port(libjpeg ${libjpeg_so} libjpeg-turbo-3.2.1
        -DENABLE_STATIC=OFF -DWITH_TURBOJPEG=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF
        -DREQUIRE_SIMD=ON)
    set(libs_depends ${zlib_so})
    add_library_port(libpng ${libpng_so} libpng-1.6.59
        -DPNG_STATIC=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DZLIB_ROOT=${SYLLABLE_LIBS}
        -DPNG_DEBUG_POSTFIX=)
    set(libs_depends ${zlib_so} ${libpng_so})
    add_library_port(freetype ${freetype_so} freetype-2.15.0
        -DFT_REQUIRE_ZLIB=ON -DFT_REQUIRE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON
        -DFT_DISABLE_BROTLI=ON -DFT_DISABLE_BZIP2=ON -DDISABLE_FORCE_DEBUG_POSTFIX=ON)

    # a program linked with all three, which it finds in the image's /usr/lib
    set(libs_test ${CMAKE_CURRENT_BINARY_DIR}/libs_test)
    add_custom_command(OUTPUT ${libs_test}/libs
        COMMAND ${CMAKE_COMMAND} -E make_directory ${libs_test}
        COMMAND ${SYLLABLE_CC} ${SYLLABLE_OPT} -Wall -pie -fPIE
                -I${SYLLABLE_LIBS}/include -I${SYLLABLE_LIBS}/include/freetype2
                -o ${libs_test}/libs ${tests}/libs.c
                -L${SYLLABLE_LIBS}/lib -lfreetype -lpng16 -lz
        DEPENDS ${tests}/libs.c ${freetype_so} ${libpng_so} ${zlib_so}
                ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(libs_program ALL DEPENDS ${libs_test}/libs)
    add_musl_program_test(libs ${libs_test}/libs)

    # add_syllable_project(name source prefix files option...) builds the
    # CMake project in source, with the toolchain file above, and installs
    # it into prefix; files are those it installs that something here uses.
    # It is configured again when its options change, and built each time:
    # its ninja builds what changed, and the install copies only what changed.
    function(add_syllable_project name source prefix files)
        set(build ${libs_build}/${name})
        set(log ${libs_build}/${name}.log)
        add_custom_target(${name} ALL
            COMMAND sh -c "( echo \"$*\" | cmp -s - ${build}/options || ${CMAKE_COMMAND} -S ${source} -B ${build} -G Ninja -DCMAKE_TOOLCHAIN_FILE=${libs_toolchain} -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} \"-DCMAKE_CXX_FLAGS_DEBUG=-g ${SYLLABLE_UBSAN_TEXT}\" -DCMAKE_INSTALL_PREFIX=${prefix} \"$@\" && echo \"$*\" > ${build}/options ) > ${log} 2>&1 && ${CMAKE_COMMAND} --build ${build} >> ${log} 2>&1 && ${CMAKE_COMMAND} --install ${build} >> ${log} 2>&1 || { cat ${log}; exit 1; }" options ${ARGN}
            BYPRODUCTS ${files}
            COMMENT "Building ${name} (log: ${log})"
            VERBATIM)
    endfunction()

    # libsyllable (../appserver/libsyllable), the C++ library of Syllable's
    # programs, libsyllable.so.8, into SYLLABLE_LIBS. The image has it in
    # /usr/lib. resource_tools, below, makes the tools for its strings.
    set(resource_tools ${CMAKE_CURRENT_BINARY_DIR}/resource-tools)
    add_syllable_project(libsyllable ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/libsyllable
        ${SYLLABLE_LIBS} ${SYLLABLE_LIBS}/lib/libsyllable.so.8
        -DCATCOMP=${resource_tools}/catcomp -DMKRES=${resource_tools}/mkres)

    # a program of its messages, loopers, files and threads, linked with
    # the image's libsyllable.so.8
    set(libsyllable_test ${CMAKE_CURRENT_BINARY_DIR}/libsyllable_test)
    add_custom_command(OUTPUT ${libsyllable_test}/libsyllable
        COMMAND ${CMAKE_COMMAND} -E make_directory ${libsyllable_test}
        COMMAND ${SYLLABLE_CXX_DYNAMIC} ${SYLLABLE_OPT} -Wall -I${SYLLABLE_LIBS}/include
                -o ${libsyllable_test}/libsyllable ${tests}/libsyllable.cpp
                -L${SYLLABLE_LIBS}/lib -lsyllable
        DEPENDS ${tests}/libsyllable.cpp ${SYLLABLE_LIBS}/lib/libsyllable.so.8
                ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(libsyllable_program ALL DEPENDS ${libsyllable_test}/libsyllable)
    add_musl_program_test(libsyllable ${libsyllable_test}/libsyllable)

    # The application server (../appserver/appserver), into appserver_root:
    # bin/appserver, and its plugins under lib/appserver. The image has it
    # in /usr.
    set(appserver_root ${CMAKE_CURRENT_BINARY_DIR}/appserver-root)
    set(appserver_files bin/appserver)
    foreach(plugin video/framebuffer video/hv_video input/keyboard input/usbkeyboard input/ps2mouse input/usbmouse
            input/pointer decorators/Blue)
        list(APPEND appserver_files lib/appserver/${plugin})
    endforeach()
    list(TRANSFORM appserver_files PREPEND ${appserver_root}/ OUTPUT_VARIABLE appserver_built)
    option(SYLLABLE_RENDER_STATS "Log layout batches in the Debug application server" OFF)
    add_syllable_project(appserver ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/appserver
        ${appserver_root} "${appserver_built}" -DSYLLABLE_RENDER_STATS=${SYLLABLE_RENDER_STATS})
    add_dependencies(appserver libsyllable freetype)

    # The registrar (../appserver/registrar), which knows the types of files
    # and the applications, into registrar_root/bin; the image has it in
    # /usr/bin.
    set(registrar_root ${CMAKE_CURRENT_BINARY_DIR}/registrar-root)
    add_syllable_project(registrar ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/registrar
        ${registrar_root} ${registrar_root}/bin/registrar)
    add_dependencies(registrar libsyllable)

    # libsyllable's translators (../translators), which read and write
    # pictures: plugins in lib/syllable/translators, in the image's /usr
    set(translator_files ${SYLLABLE_LIBS}/lib/syllable/translators/png
        ${SYLLABLE_LIBS}/lib/syllable/translators/jpeg)
    add_syllable_project(translators ${CMAKE_CURRENT_SOURCE_DIR}/../translators
        ${SYLLABLE_LIBS} "${translator_files}")
    add_dependencies(translators libsyllable libpng libjpeg)

    # a program that writes JPEG pictures with the image's libjpeg and reads
    # them with the translator
    set(jpeg_test ${CMAKE_CURRENT_BINARY_DIR}/jpeg_test)
    add_custom_command(OUTPUT ${jpeg_test}/jpeg
        COMMAND ${CMAKE_COMMAND} -E make_directory ${jpeg_test}
        COMMAND ${SYLLABLE_CXX_DYNAMIC} ${SYLLABLE_OPT} -Wall -I${SYLLABLE_LIBS}/include
                -o ${jpeg_test}/jpeg ${tests}/jpeg.cpp
                -L${SYLLABLE_LIBS}/lib -lsyllable -ljpeg
        DEPENDS ${tests}/jpeg.cpp ${SYLLABLE_LIBS}/lib/libsyllable.so.8 ${libjpeg_so}
                ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        VERBATIM)
    add_custom_target(jpeg_program ALL DEPENDS ${jpeg_test}/jpeg)
    add_musl_program_test(jpeg ${jpeg_test}/jpeg)
    if(SYLLABLE_CPU STREQUAL "i686")
        # Raw CPUID still reports SSE2, but the kernel cannot save XMM.
        set(MUSL_TEST_VARIANT no_fxsr)
        set(MUSL_TEST_CPU_MODEL qemu32,fxsr=off)
        add_musl_program_test(jpeg ${jpeg_test}/jpeg)
        unset(MUSL_TEST_CPU_MODEL)
        unset(MUSL_TEST_VARIANT)
    endif()

    # catcomp and mkres make the resources of libsyllable and of the
    # applications: their strings and icons; keymapconv makes a keymap of the
    # application server from its text. Static with musl, as the afs tools
    # below: the same programs run on the build host and on Syllable.
    foreach(tool catalog/catcomp rescopy/mkres keymapconv/keymapconv)
        get_filename_component(name ${tool} NAME)
        set(source ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/utils/${tool}.cpp)
        add_custom_command(OUTPUT ${resource_tools}/${name}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${resource_tools}
            COMMAND ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-g++ -static ${SYLLABLE_OPT} -Wall
                    -I${CMAKE_CURRENT_SOURCE_DIR}/../appserver/libsyllable/include
                    -I${CMAKE_CURRENT_SOURCE_DIR}/headers
                    -o ${resource_tools}/${name} ${source}
            DEPENDS ${source} ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC}
            VERBATIM)
    endforeach()
    # The keymaps of other/keymaps for the Latin script, the only one that is
    # supported for now (owner, 2026-12-15): the login window has a list of
    # them.
    set(keymap_dir ${resource_tools}/keymaps)
    file(GLOB keymap_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../../other/keymaps/*.map)
    list(FILTER keymap_sources EXCLUDE REGEX "/(Anglo-Frisian|Arabic|Armenian|Azeri-Cyrillic|\
Belarusian\\.|Belarusian-phonetic|Bulgarian|Burmese|Cherokee|Devanagari|Dhivehi|Futh|Georgian|Gothic|\
Greek|Hebrew|Inuktitut|Kazakh|Kyrgyz|Lao|Macedonian|Mongolian|Ogham|Persian|Russian|Serbian-Cyrillic|\
Syriac|Tajik|Tatar|Thai|Tifinagh|Turkmen-Cyrillic|Ukrainian|Uzbek)[^/]*$")
    set(keymaps)
    set(keymap_commands)
    foreach(source ${keymap_sources})
        get_filename_component(name ${source} NAME_WLE)
        list(APPEND keymaps ${keymap_dir}/${name})
        list(APPEND keymap_commands COMMAND ${resource_tools}/keymapconv ${source} ${keymap_dir}/${name})
    endforeach()
    add_custom_command(OUTPUT ${keymaps}
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${keymap_dir}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${keymap_dir}
        ${keymap_commands}
        DEPENDS ${resource_tools}/keymapconv ${keymap_sources}
        COMMENT "Making the keymaps"
        VERBATIM)
    add_custom_target(resource_tools ALL DEPENDS ${resource_tools}/catcomp ${resource_tools}/mkres ${keymaps})
    add_dependencies(libsyllable resource_tools)

    include(${CMAKE_CURRENT_SOURCE_DIR}/../media/audio/build.cmake)
    include(${CMAKE_CURRENT_SOURCE_DIR}/../media/playback/build.cmake)
    option(SYLLABLE_MEDIAPLAYER "Install MediaPlayer and the shared playback engine" ON)

    # The applications (../../apps), into apps_root/bin; the image has them
    # in /usr/bin, and in /usr/share/applications the .desktop files that put
    # them in the menu of the dock, whose plugins are in /usr/lib/syllable/dock.
    set(apps_root ${CMAKE_CURRENT_BINARY_DIR}/apps-root)
    set(app_files ${apps_root}/bin/NightCourier ${apps_root}/bin/AView ${apps_root}/bin/Settings ${apps_root}/bin/SysInfo ${apps_root}/bin/aclock ${apps_root}/bin/aedit
        ${apps_root}/bin/aterm ${apps_root}/bin/Dock ${apps_root}/bin/FileBrowser ${apps_root}/bin/desktop ${apps_root}/bin/dlogin)
    set(dock_plugin_files ${apps_root}/lib/syllable/dock/Clock.so)
    set(desktop_files ${apps_root}/share/applications/AView.desktop
        ${apps_root}/share/applications/NightCourier.desktop
        ${apps_root}/share/applications/FileBrowser.desktop
        ${apps_root}/share/applications/Settings.desktop
        ${apps_root}/share/applications/SysInfo.desktop
        ${apps_root}/share/applications/aclock.desktop
        ${apps_root}/share/applications/aedit.desktop
        ${apps_root}/share/applications/aterm.desktop)
    set(player_dir "")
    if(SYLLABLE_MEDIAPLAYER)
        set(player_dir ${CMAKE_CURRENT_BINARY_DIR}/playback)
        set(player_libs ${player_dir}/libplayback.so.1 ${player_dir}/libvideoview.so.1)
        list(APPEND app_files ${apps_root}/bin/MediaPlayer)
        list(APPEND desktop_files ${apps_root}/share/applications/MediaPlayer.desktop)
        set(ffmpeg_src ${SYLLABLE_LIBS_SOURCE}/ffmpeg-9.1)
        if(NOT EXISTS "${ffmpeg_src}/RELEASE")
            message(FATAL_ERROR "Run sh tools/fetch-playback.sh ${SYLLABLE_LIBS_SOURCE} or set SYLLABLE_MEDIAPLAYER=OFF")
        endif()
        set(player_docs ${ffmpeg_src}/COPYING.LGPLv2.1 ${ffmpeg_src}/LICENSE.md
            ${CMAKE_CURRENT_SOURCE_DIR}/../media/playback/NOTICE)
    endif()
    add_syllable_project(apps ${CMAKE_CURRENT_SOURCE_DIR}/../../apps ${apps_root} "${app_files};${dock_plugin_files};${desktop_files}"
        -DCATCOMP=${resource_tools}/catcomp -DMKRES=${resource_tools}/mkres -DPLAYER_DIR=${player_dir})
    add_dependencies(apps libsyllable resource_tools)
    if(SYLLABLE_MEDIAPLAYER)
        add_dependencies(apps videoview)
        # Reuse the real window and its embedded resources in manual tests.
        set(player_source ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/media/mediaplayer)
        set(player_build ${libs_build}/apps/media/mediaplayer)
        add_custom_target(player_checks
            COMMAND ${SYLLABLE_CXX_DYNAMIC} ${SYLLABLE_OPT} -std=gnu++17 -Wall -I${SYLLABLE_LIBS}/include
                -idirafter ${CMAKE_CURRENT_SOURCE_DIR}/../include -I${player_source} -I${player_build}
                -o ${player_dir}/playercheck ${player_source}/MediaPlayer.cpp ${tests}/playercheck.cpp
                ${player_libs} ${audio_lib} -L${SYLLABLE_LIBS}/lib -lsyllable -Wl,--as-needed -lpng -ljpeg -lz
            COMMAND ${SYLLABLE_STRIP} ${player_dir}/playercheck
            COMMAND ${CMAKE_OBJCOPY} --add-section .aresources=${player_build}/mediaplayer.res ${player_dir}/playercheck
            DEPENDS apps mixer_checks VERBATIM)
    endif()
endif()

# bash, unchanged from upstream (tools/fetch-bash.sh), built against our
# musl, with what bash's configure enables by default: line editing and
# history are for the console (owner, 2026-12-11).
if(SYLLABLE_USERLAND)
    include(ProcessorCount)
    ProcessorCount(bash_jobs)
    # add_bash(target dir compiler...) builds bash in dir as dir/bash;
    # the rest of the arguments is the compiler, and what the result
    # depends on comes in bash_depends.
    function(add_bash target dir)
        string(REPLACE ";" " " cc_text "${ARGN}")
        add_custom_command(OUTPUT ${dir}/bash
            COMMAND ${CMAKE_COMMAND} -E rm -rf ${dir}/build
            COMMAND ${CMAKE_COMMAND} -E make_directory ${dir}/build
            COMMAND ${CMAKE_COMMAND} -E chdir ${dir}/build
                    ${SYLLABLE_BASH_SOURCE}/configure --quiet "CC=${cc_text}"
                    CC_FOR_BUILD=${CMAKE_C_COMPILER} "CFLAGS=${SYLLABLE_OPT_TEXT}"
                    --host=i386-linux-musl --build=${CMAKE_HOST_SYSTEM_PROCESSOR}-pc-linux-gnu
                    --without-bash-malloc
            COMMAND sh -c "make -C ${dir}/build -j${bash_jobs} > ${dir}/make.log 2>&1"
            COMMAND strip -o ${dir}/bash ${dir}/build/bash
            DEPENDS ${bash_depends}
            COMMENT "Building bash against musl (log: ${dir}/make.log)"
            VERBATIM)
        add_custom_target(${target} ALL DEPENDS ${dir}/bash)
    endfunction()
    set(tests ${CMAKE_CURRENT_SOURCE_DIR}/kernel/tests)
    set(bash_dir ${CMAKE_CURRENT_BINARY_DIR}/bash)
    set(bash_depends ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC})
    add_bash(bash ${bash_dir} ${MUSL_CC})
    add_musl_program_test(bash ${bash_dir}/bash ${tests}/bash_script.sh)

    # The same bash linked with libc.so, on the same script.
    set(bash_depends ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC})
    add_bash(bash_dynamic ${CMAKE_CURRENT_BINARY_DIR}/bash_dynamic ${SYLLABLE_CC} ${SYLLABLE_NO_PIE})
    set(MUSL_TEST_EXPECT bash)
    add_musl_program_test(bash_dynamic ${CMAKE_CURRENT_BINARY_DIR}/bash_dynamic/bash
        ${tests}/bash_script.sh)
    unset(MUSL_TEST_EXPECT)

    # toybox, as upstream has it (tools/fetch-toybox.sh): the tools
    # for files and text, one program with a link for each command.
    # tools/toybox.config lists the commands. It builds in its source
    # directory, so that is copied, and our patches, tools/toybox-patches,
    # are applied to the copy. Its default OPTIMIZE is for size (-Os):
    # ours keeps the rest of it.
    set(toybox_dir ${CMAKE_CURRENT_BINARY_DIR}/toybox)
    file(GLOB toybox_patches ${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/toybox-patches/*.patch)
    set(toybox_config ${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/toybox.config)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/musl-cc.in ${CMAKE_CURRENT_BINARY_DIR}/musl-cc @ONLY
        FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    add_custom_command(OUTPUT ${toybox_dir}/bin/toybox
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${toybox_dir}/build ${toybox_dir}/bin
        COMMAND cp -a ${SYLLABLE_TOYBOX_SOURCE} ${toybox_dir}/build
        COMMAND sh -c "for p in \"$@\"; do patch -s -p1 -d ${toybox_dir}/build < \"$p\" || exit 1; done" patches ${toybox_patches}
        COMMAND ${CMAKE_COMMAND} -E env CC=${CMAKE_CURRENT_BINARY_DIR}/musl-cc HOSTCC=${CMAKE_C_COMPILER}
                PREFIX=${toybox_dir}/bin
                "OPTIMIZE=${SYLLABLE_OPT_TEXT} -ffunction-sections -fdata-sections -fno-strict-aliasing"
                sh -c "cd ${toybox_dir}/build && make allnoconfig KCONFIG_ALLCONFIG=${toybox_config} > ../make.log 2>&1 && make install_flat >> ../make.log 2>&1"
        DEPENDS ${toybox_config} ${toybox_patches} ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC}
                ${CMAKE_CURRENT_BINARY_DIR}/musl-cc
        COMMENT "Building toybox against musl (log: ${toybox_dir}/make.log)"
        VERBATIM)
    add_custom_target(toybox ALL DEPENDS ${toybox_dir}/bin/toybox)

    # An image of our own: a CD with init and the admin service that it
    # starts, /usr/libexec/admind, the dynamically linked bash,
    # toybox, libc.so, which is also the loader, hello as a first program,
    # in /usr/lib, stripped, libsyllable.so.8 with the C++ libraries
    # of our GCC that it needs, zlib, libpng, FreeType and libjpeg, the time
    # zones in /usr/share/zoneinfo, and the application server,
    # /usr/bin/appserver, with its drivers for
    # the frame buffer, the keyboards and the mice in /usr/lib/appserver,
    # its fonts in /usr/share/fonts and its keymaps in /usr/share/keymaps,
    # the registrar and the applications
    # in /usr/bin, with the applications' .desktop files in
    # /usr/share/applications, icons in /usr/share/icons/syllable and
    # wallpapers in /usr/share/wallpapers, and
    # libsyllable's translators in /usr/lib/syllable/translators.
    # Nothing of the released system is on it. image_test boots it and
    # types at the bash that init starts on the first serial port, which
    # must behave as a terminal. The tests above boot a copy with their
    # own files added.
    set(image_dir ${CMAKE_CURRENT_BINARY_DIR}/image)
    add_test(NAME user_instruction_fixtures_test COMMAND sh
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/test-user-instructions.sh
        ${SYLLABLE_GCC_PREFIX} ${MUSL_PREFIX})
    add_test(NAME user_instructions_test COMMAND sh
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/check-user-instructions.sh
        ${CMAKE_CURRENT_BINARY_DIR} ${SYLLABLE_CPU} ${SYLLABLE_GCC_PREFIX} ${MUSL_PREFIX})
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/cpu-profile" CONTENT "${SYLLABLE_CPU}\n")
    set(init_source ${CMAKE_CURRENT_SOURCE_DIR}/../init/init.c)
    # Syllable's DHCP client
    set(dhcpc_source ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/utils/dhcpc/dhcpc.c)
    # The time zones: compiled for the C library, and tzdata.zi, their
    # source in one file, which the C++ library reads, with leapseconds.
    # tzdata.zi is made as upstream's Makefile does, without its comments.
    set(tz_files)
    foreach(region africa antarctica asia australasia europe northamerica southamerica etcetera backward)
        list(APPEND tz_files ${SYLLABLE_TZDATA_SOURCE}/${region})
    endforeach()
    file(STRINGS ${SYLLABLE_TZDATA_SOURCE}/version tz_version)
    set(zoneinfo ${image_dir}/root/usr/share/zoneinfo)
    # Syllable's own fonts, unchanged (owner), all in one directory as 0.6.7
    # had them in /system/fonts: base/, Bitstream Vera's .ttf files and, for
    # what is drawn without a choice of font, four of DejaVu's
    set(fonts_dir ${CMAKE_CURRENT_SOURCE_DIR}/../../other/fonts)
    file(GLOB font_files ${fonts_dir}/base/*.ttf ${fonts_dir}/vera/*.ttf ${fonts_dir}/dejavu/*.ttf)
    # the pictures for the desktop, which must come with their credits
    set(wallpapers_dir ${CMAKE_CURRENT_SOURCE_DIR}/../../other/wallpapers)
    file(GLOB wallpaper_files ${wallpapers_dir}/*.png ${wallpapers_dir}/*.jpg)
    # the icons that the registrar, the desktop and the dock use
    set(icons_dir ${CMAKE_CURRENT_SOURCE_DIR}/../../other/icons)
    file(GLOB icon_files ${icons_dir}/*.png)
    file(GLOB type_icon_files ${icons_dir}/filetypes/*.png)
    file(GLOB dock_icon_files ${icons_dir}/Dock/*.png)
    set(appserver_commands)
    foreach(file ${appserver_files})
        list(APPEND appserver_commands COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/${file} ${appserver_root}/${file})
    endforeach()
    set(app_commands)
    if(SYLLABLE_MEDIAPLAYER)
        list(APPEND app_commands
            COMMAND ${CMAKE_COMMAND} -E copy ${player_libs} ${image_dir}/root/usr/lib
            COMMAND ${CMAKE_COMMAND} -E make_directory ${image_dir}/root/usr/share/doc/ffmpeg
            COMMAND ${CMAKE_COMMAND} -E copy ${player_docs} ${image_dir}/root/usr/share/doc/ffmpeg)
    endif()
    foreach(file ${translator_files})
        get_filename_component(name ${file} NAME)
        list(APPEND app_commands COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/syllable/translators/${name} ${file})
    endforeach()
    foreach(file ${dock_plugin_files})
        get_filename_component(name ${file} NAME)
        list(APPEND app_commands COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/syllable/dock/${name} ${file})
    endforeach()
    foreach(file ${app_files} ${registrar_root}/bin/registrar)
        get_filename_component(name ${file} NAME)
        list(APPEND app_commands COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/bin/${name} ${file})
    endforeach()
    add_custom_command(OUTPUT ${image_dir}/syllable.iso
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${image_dir}/root
        COMMAND ${CMAKE_COMMAND} -E make_directory ${image_dir}/root/sbin
                ${image_dir}/root/bin ${image_dir}/root/lib ${image_dir}/root/etc
                ${image_dir}/root/var/log ${image_dir}/root/usr/lib ${image_dir}/root/usr/bin
                ${image_dir}/root/root ${image_dir}/root/home ${image_dir}/root/var/lib
                ${image_dir}/root/usr/libexec
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/sbin/init ${init_source}
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/usr/libexec/admind ${CMAKE_CURRENT_SOURCE_DIR}/../init/admind.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/accounts.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/network.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/interfaces.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/files.c
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/sbin/ifup ${CMAKE_CURRENT_SOURCE_DIR}/../init/ifup.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/interfaces.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/files.c
        COMMAND ${CMAKE_COMMAND} -E create_symlink ifup ${image_dir}/root/sbin/ifdown
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/sbin/format ${CMAKE_CURRENT_SOURCE_DIR}/../init/format.c
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/sbin/dhcpc ${dhcpc_source}
        # Limine's installer, which the install library runs
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/host/limine ${image_dir}/root/sbin/limine
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/bin/attr ${CMAKE_CURRENT_SOURCE_DIR}/../init/attr.c
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/bin/index ${CMAKE_CURRENT_SOURCE_DIR}/../init/index.c
        COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${image_dir}/root/bin/query ${CMAKE_CURRENT_SOURCE_DIR}/../init/query.c
        COMMAND ${SYLLABLE_CC} ${SYLLABLE_OPT} -Wall -pie -fPIE -o ${image_dir}/root/bin/hello ${tests}/hello.c
        COMMAND cp -a ${toybox_dir}/bin/. ${image_dir}/root/bin
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/bash_dynamic/bash ${image_dir}/root/bin/bash
        # system() and popen() run /bin/sh
        COMMAND ${CMAKE_COMMAND} -E create_symlink bash ${image_dir}/root/bin/sh
        COMMAND ${CMAKE_COMMAND} -E copy ${MUSL_PREFIX}/lib/libc.so ${image_dir}/root/lib/ld-musl-i386.so.1
        COMMAND ${CMAKE_COMMAND} -E copy ${audiod} ${image_dir}/root/usr/libexec
        COMMAND ${CMAKE_COMMAND} -E copy ${audio_lib} ${image_dir}/root/usr/lib
        COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/libstdc++.so.6 ${SYLLABLE_GCC_PREFIX}/i386-linux-musl/lib/libstdc++.so.6
        COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/libgcc_s.so.1 ${SYLLABLE_GCC_PREFIX}/i386-linux-musl/lib/libgcc_s.so.1
        COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/libsyllable.so.8 ${SYLLABLE_LIBS}/lib/libsyllable.so.8
        COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/libz.so.1 ${zlib_so}
        COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/libpng16.so.16 ${libpng_so}
        COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/libjpeg.so.62 ${libjpeg_so}
        COMMAND ${SYLLABLE_STRIP} -o ${image_dir}/root/usr/lib/libfreetype.so.6 ${freetype_so}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${image_dir}/root/usr/lib/appserver/video
                ${image_dir}/root/usr/lib/appserver/input
                ${image_dir}/root/usr/lib/appserver/decorators
                ${image_dir}/root/usr/lib/syllable/translators
                ${image_dir}/root/usr/lib/syllable/dock
        ${appserver_commands}
        ${app_commands}
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_BINARY_DIR}/cpu-profile ${image_dir}/root/etc/cpu-profile
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/../init/motd ${image_dir}/root/etc/motd
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/../init/hosts ${image_dir}/root/etc/hosts
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/../init/hostname ${image_dir}/root/etc/hostname
        COMMAND ${CMAKE_COMMAND} -E make_directory ${image_dir}/root/etc/network
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/../init/interfaces ${image_dir}/root/etc/network/interfaces
        # The accounts: root, and the user syllable, each with the name for a
        # password (owner), until an installer asks for them. Only root may
        # read the passwords, and only root enters its home.
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/../init/passwd ${image_dir}/root/etc/passwd
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/../init/group ${image_dir}/root/etc/group
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/../init/shadow ${image_dir}/root/etc/shadow
        COMMAND chmod 600 ${image_dir}/root/etc/shadow
        COMMAND chmod 700 ${image_dir}/root/root
        # the name servers are written while the system runs: init makes /run
        COMMAND ${CMAKE_COMMAND} -E create_symlink /run/resolv.conf ${image_dir}/root/etc/resolv.conf
        COMMAND ${CMAKE_COMMAND} -E create_symlink /run ${image_dir}/root/var/run
        COMMAND ${ZIC} -d ${zoneinfo} ${tz_files}
        COMMAND sh -c "{ echo '# version ${tz_version}'; sed -e 's/[[:space:]]*#.*//' -e '/^$/d' \"$@\"; } > ${zoneinfo}/tzdata.zi" tzdata ${tz_files}
        COMMAND ${CMAKE_COMMAND} -E copy ${SYLLABLE_TZDATA_SOURCE}/leapseconds ${zoneinfo}/leapseconds
        COMMAND ${CMAKE_COMMAND} -E make_directory ${image_dir}/root/usr/share/fonts
        COMMAND ${CMAKE_COMMAND} -E copy ${font_files} ${image_dir}/root/usr/share/fonts
        COMMAND ${CMAKE_COMMAND} -E make_directory ${image_dir}/root/usr/share/keymaps
        COMMAND ${CMAKE_COMMAND} -E copy ${keymaps} ${image_dir}/root/usr/share/keymaps
        COMMAND ${CMAKE_COMMAND} -E make_directory ${image_dir}/root/usr/share/applications
                ${image_dir}/root/usr/share/icons/syllable/Dock
                ${image_dir}/root/usr/share/icons/syllable/filetypes
                ${image_dir}/root/usr/share/wallpapers ${image_dir}/root/usr/share/doc/wallpapers
        COMMAND ${CMAKE_COMMAND} -E copy ${desktop_files} ${image_dir}/root/usr/share/applications
        COMMAND ${CMAKE_COMMAND} -E copy ${icon_files} ${image_dir}/root/usr/share/icons/syllable
        COMMAND ${CMAKE_COMMAND} -E copy ${dock_icon_files} ${image_dir}/root/usr/share/icons/syllable/Dock
        COMMAND ${CMAKE_COMMAND} -E copy ${type_icon_files} ${image_dir}/root/usr/share/icons/syllable/filetypes
        COMMAND ${CMAKE_COMMAND} -E copy ${wallpaper_files} ${image_dir}/root/usr/share/wallpapers
        COMMAND ${CMAKE_COMMAND} -E copy ${wallpapers_dir}/CREDITS ${image_dir}/root/usr/share/doc/wallpapers/CREDITS
        COMMAND xorriso -as mkisofs -quiet -R -uid 0 -gid 0 -o ${image_dir}/syllable.iso ${image_dir}/root
        DEPENDS ${player_libs} ${player_docs} ${audiod} ${audio_lib} ${CMAKE_CURRENT_BINARY_DIR}/cpu-profile ${init_source} ${CMAKE_CURRENT_SOURCE_DIR}/../init/admin.h ${CMAKE_CURRENT_SOURCE_DIR}/../init/admind.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/accounts.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/accounts.h ${dhcpc_source} ${CMAKE_CURRENT_BINARY_DIR}/host/limine ${CMAKE_CURRENT_SOURCE_DIR}/../init/format.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/attr.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/index.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/query.c ${tests}/hello.c
                ${CMAKE_CURRENT_SOURCE_DIR}/../init/motd
                ${CMAKE_CURRENT_SOURCE_DIR}/../init/hosts ${CMAKE_CURRENT_SOURCE_DIR}/../init/hostname
                ${CMAKE_CURRENT_SOURCE_DIR}/../init/interfaces ${CMAKE_CURRENT_SOURCE_DIR}/../init/interfaces.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/interfaces.h
                ${CMAKE_CURRENT_SOURCE_DIR}/../init/ifup.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/files.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/files.h ${CMAKE_CURRENT_SOURCE_DIR}/../init/network.c ${CMAKE_CURRENT_SOURCE_DIR}/../init/network.h
                ${CMAKE_CURRENT_SOURCE_DIR}/../init/passwd
                ${CMAKE_CURRENT_SOURCE_DIR}/../init/group
                ${CMAKE_CURRENT_SOURCE_DIR}/../init/shadow
                ${tz_files} ${SYLLABLE_TZDATA_SOURCE}/version ${SYLLABLE_TZDATA_SOURCE}/leapseconds
                ${font_files} ${keymaps}
                ${CMAKE_CURRENT_BINARY_DIR}/bash_dynamic/bash ${toybox_dir}/bin/toybox
                ${MUSL_PREFIX}/lib/libc.a ${MUSL_PREFIX}/lib/libc.so
                ${SYLLABLE_LIBS}/lib/libsyllable.so.8
                ${zlib_so} ${libpng_so} ${freetype_so} ${libjpeg_so}
                ${appserver_built} ${translator_files} ${app_files} ${dock_plugin_files} ${desktop_files}
                ${registrar_root}/bin/registrar ${icon_files} ${dock_icon_files}
                ${type_icon_files} ${wallpaper_files} ${wallpapers_dir}/CREDITS
                ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
        COMMENT "Writing our own image, ${image_dir}/syllable.iso"
        VERBATIM)
    add_custom_target(image ALL DEPENDS ${image_dir}/syllable.iso)
    add_test(NAME image_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DIMAGE=${image_dir}/syllable.iso
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/image_test
        "-DEXPECT=Interrupts go through the I/O APIC"
        -P ${tests}/image_test.cmake)
    # image_up_test: the same on one processor, as a machine with one has,
    # now that the tests have two
    add_test(NAME image_up_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DIMAGE=${image_dir}/syllable.iso
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/image_up_test
        -DCPUS=1
        "-DEXPECT=Interrupts go through the I/O APIC"
        -P ${tests}/image_test.cmake)
    # image_pic_test: the same with the 8259s, as a machine without ACPI
    # has (kernel/irq.c); its network card's IRQ is level-triggered, as
    # ACPI's _PRT says
    add_test(NAME image_pic_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DIMAGE=${image_dir}/syllable.iso
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/image_pic_test
        -DARGS=disable_ioapic=true
        "-DEXPECT=Interrupts go through the 8259s"
        -P ${tests}/image_test.cmake)
    # image_arat_test: the same as image_test on a processor whose local
    # APIC timer never stops (ARAT), so that the kernel masks the PIT's
    # interrupt (kernel/timer.c apic_timer_started()): the local APIC timer
    # alone moves the clock and ends the sleeps of talk_shell.sh
    add_test(NAME image_arat_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DIMAGE=${image_dir}/syllable.iso
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/image_arat_test
        -DCPU_MODEL=qemu32,+arat
        "-DEXPECT=The PIT's interrupt is off"
        -P ${tests}/image_test.cmake)
    # The afs tools for the build host, mkfs.afs, afscp and fsck.afs
    # (fs/afs/host): the afs driver's own sources with kernel_shim.c in place
    # of the kernel, and the check of fsck.afs, which is no driver code,
    # built as kernel code into one object. Only its afsh_* names are left
    # global, so that open() and the like in it do not meet the C library's
    # when it is linked into a program.
    set(afs_dir ${CMAKE_CURRENT_SOURCE_DIR}/fs/afs)
    set(host_dir ${CMAKE_CURRENT_BINARY_DIR}/host)
    add_library(afs_host_objs OBJECT
        ${afs_dir}/afs.c ${afs_dir}/balloc.c ${afs_dir}/afs_inode.c
        ${afs_dir}/attribs.c ${afs_dir}/index.c ${afs_dir}/journal.c
        ${afs_dir}/stream.c ${afs_dir}/btree.c ${afs_dir}/bt_delete.c
        ${afs_dir}/keycmp.c ${afs_dir}/host/kernel_shim.c ${afs_dir}/host/check.c
        kernel/lib/vsprintf.c kernel/lib/ct_flags.c kernel/lib/ct_upper.c)
    target_link_libraries(afs_host_objs PRIVATE kernel_cflags)
    target_compile_definitions(afs_host_objs PRIVATE __LOADABLE__)
    add_custom_command(OUTPUT ${host_dir}/afs_host.o
        COMMAND ${CMAKE_COMMAND} -E make_directory ${host_dir}
        COMMAND ${CMAKE_LINKER} -r -m elf_i386 -o ${host_dir}/afs_host.o $<TARGET_OBJECTS:afs_host_objs>
        COMMAND ${CMAKE_OBJCOPY} -w -G afsh_* ${host_dir}/afs_host.o
        DEPENDS afs_host_objs $<TARGET_OBJECTS:afs_host_objs>
        COMMAND_EXPAND_LISTS VERBATIM)
    # The kernel code calls with a stack aligned to 4 bytes.
    foreach(tool mkfs.afs:mkfs_afs.c afscp:afscp.c fsck.afs:fsck_afs.c)
        string(REPLACE ":" ";" tool ${tool})
        list(GET tool 0 name)
        list(GET tool 1 source)
        add_custom_command(OUTPUT ${host_dir}/${name}
            COMMAND ${MUSL_CC} -static ${SYLLABLE_OPT} -Wall -mincoming-stack-boundary=2
                    -o ${host_dir}/${name} ${afs_dir}/host/${source}
                    ${afs_dir}/host/host_io.c ${host_dir}/afs_host.o
            DEPENDS ${afs_dir}/host/${source} ${afs_dir}/host/host_io.c
                    ${afs_dir}/host/host_io.h ${afs_dir}/host/host.h
                    ${host_dir}/afs_host.o ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC}
            VERBATIM)
    endforeach()
    # Limine's installer (system/boot/limine), static with musl: the same
    # program runs on the build host, for the disk image, and on Syllable,
    # where the install library runs it.
    set(limine_dir ${CMAKE_SOURCE_DIR}/../../boot/limine)
    add_custom_command(OUTPUT ${host_dir}/limine
        COMMAND ${CMAKE_COMMAND} -E make_directory ${host_dir}
        COMMAND ${MUSL_CC} -static ${SYLLABLE_OPT} -std=c99 -D_FILE_OFFSET_BITS=64
                -o ${host_dir}/limine ${limine_dir}/limine.c
        DEPENDS ${limine_dir}/limine.c ${limine_dir}/limine-bios-hdd.h
                ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC}
        VERBATIM)
    add_custom_target(afs_host_tools ALL DEPENDS ${host_dir}/limine ${host_dir}/mkfs.afs ${host_dir}/afscp ${host_dir}/fsck.afs)
    add_test(NAME afs_host_test COMMAND ${CMAKE_COMMAND}
        -DMKFS=${host_dir}/mkfs.afs -DAFSCP=${host_dir}/afscp -DFSCK=${host_dir}/fsck.afs
        -DTREE=${image_dir}/root
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/afs_host_test
        -P ${tests}/afs_host_test.cmake)

    # The same system on a volume that can be written, ${image_dir}/root.afs,
    # made by mkfs.afs. own_disk_test starts the system from a copy of it. The
    # kernel and the drivers are not on it; to start it:
    #   qemu-system-i386 -kernel kernel/kernel.so -initrd "$(cat release_modules.txt)"
    #     -append "rootfs=afs root=/dev/disk/ata/hda/raw" -drive file=image/root.afs,format=raw
    add_custom_command(OUTPUT ${image_dir}/root.afs
        COMMAND ${host_dir}/mkfs.afs -s 128M -d ${image_dir}/root ${image_dir}/root.afs
        DEPENDS ${image_dir}/syllable.iso ${host_dir}/mkfs.afs
        COMMENT "Writing our own system to an afs volume, ${image_dir}/root.afs"
        VERBATIM)
    add_custom_target(root_volume ALL DEPENDS ${image_dir}/root.afs)

    # The disk that starts by itself, ${image_dir}/syllable.img: that volume
    # with all the drivers as the second partition, and a first one of FAT
    # with the boot loader Limine, the kernel and the drivers it loads
    # (boot_modules.txt) (tools/make-disk.sh). To start it:
    #   qemu-system-i386 -drive file=image/syllable.img,format=raw -serial stdio
    # Made when the build host has the tools for FAT and sfdisk.
    find_program(MCOPY mcopy)
    find_program(MKFS_FAT mkfs.fat)
    find_program(SFDISK sfdisk)
    if(MCOPY AND MKFS_FAT AND SFDISK)
        set(module_files "")
        foreach(driver ${REBUILT_DRIVERS})
            string(REGEX REPLACE ":.*" "" name ${driver})
            list(APPEND module_files ${CMAKE_BINARY_DIR}/modules/${name})
        endforeach()
        add_custom_command(OUTPUT ${image_dir}/syllable.img
            COMMAND sh ${CMAKE_SOURCE_DIR}/../../../tools/make-disk.sh ${image_dir}/syllable.img
                    ${image_dir}/root.afs ${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
                    ${CMAKE_BINARY_DIR}/release_modules.txt ${CMAKE_BINARY_DIR}/boot_modules.txt
                    ${host_dir}/limine ${limine_dir}/limine-bios.sys ${host_dir}/afscp
            DEPENDS ${image_dir}/root.afs kernel ${host_dir}/limine ${limine_dir}/limine-bios.sys ${host_dir}/afscp ${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so ${module_files}
                    ${CMAKE_SOURCE_DIR}/../../../tools/make-disk.sh
            COMMENT "Making the disk that starts by itself, ${image_dir}/syllable.img"
            VERBATIM)
        add_custom_target(disk_image ALL DEPENDS ${image_dir}/syllable.img)
        # The disk starts with nothing given to QEMU but the disk.
        if(SYLLABLE_CPU STREQUAL "sse2")
            add_test(NAME cpu_reject_test COMMAND ${CMAKE_COMMAND}
                -DDISK=${image_dir}/syllable.img
                -DLOG=${CMAKE_CURRENT_BINARY_DIR}/cpu_reject_test.log
                -P ${tests}/cpu_reject_test.cmake)
        endif()
        if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT SYLLABLE_LOCK_ORDER)
            include(${tests}/cpu_release.cmake)
        endif()
        add_test(NAME boot_disk_test COMMAND ${CMAKE_COMMAND}
            -DDISK=${image_dir}/syllable.img -DFSCK=${host_dir}/fsck.afs -DAFSCP=${host_dir}/afscp
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/boot_disk_test
            -P ${tests}/boot_disk_test.cmake)
        # A program of kernel/tests, NAME.c, on a copy of the disk, run by
        # the shell as talk_TALK.sh says (disk_program_test.cmake); the rest
        # are -D arguments of that file, such as QEMU_ARGS and TALK_ENV.
        function(build_disk_program name)
            set(program ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/${name})
            if(NOT TARGET disk_program_${name})
                add_custom_command(OUTPUT ${program}
                    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/disk_programs
                    COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -o ${program} ${tests}/${name}.c
                    DEPENDS ${tests}/${name}.c ${MUSL_PREFIX}/lib/libc.a ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
                    VERBATIM)
                add_custom_target(disk_program_${name} ALL DEPENDS ${program})
            endif()
        endfunction()
        build_disk_program(cpubench)
        set_property(TARGET disk_program_cpubench PROPERTY EXCLUDE_FROM_ALL TRUE)
        build_disk_program(fbbench)
        set_property(TARGET disk_program_fbbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        build_disk_program(remapbench)
        set_property(TARGET disk_program_remapbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        build_disk_program(swapbench)
        set_property(TARGET disk_program_swapbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        function(add_disk_program_test test name talk)
            build_disk_program(${name})
            set(program ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/${name})
            add_test(NAME ${test} COMMAND ${CMAKE_COMMAND}
                -DDISK=${image_dir}/syllable.img -DAFSCP=${host_dir}/afscp -DPROGRAM=${program}
                -DTALK=talk_${talk}.sh -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${test} ${ARGN}
                -P ${tests}/disk_program_test.cmake)
        endfunction()
        add_disk_program_test(remap_test remap remap)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/remap
            APPEND DEPENDS ${tests}/access_fault.h)
        # Exercise paging on a disposable disk. Only an explicit test build
        # can evict a chosen page or simulate a disk error.
        add_disk_program_test(swap_test swap swap -DSWAP=ON -DRAM=96)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/swap
            APPEND DEPENDS ${tests}/access_fault.h)
        if(SYLLABLE_SWAP_TEST)
            add_disk_program_test(swap_fault_test swap swap -DSWAP=ON -DTALK_ENV=SWAP_FAULTS=1)
        endif()
        # /dev/graphics/framebuffer, on the screen that Limine left: the
        # program takes it, draws, and gives it back
        add_disk_program_test(framebuffer_test framebuffer framebuffer -DTALK_ENV=FB_CACHE=PAT)
        add_disk_program_test(framebuffer_mtrr_test framebuffer framebuffer
            -DCPU_MODEL=qemu32,-pat,+mtrr -DTALK_ENV=FB_CACHE=UC)
        add_disk_program_test(framebuffer_uc_test framebuffer framebuffer
            -DCPU_MODEL=qemu32,-pat,-mtrr -DTALK_ENV=FB_CACHE=UC)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/framebuffer
            APPEND DEPENDS ${tests}/access_fault.h ${tests}/../inc/mtrr.h)
        # the time of day and the battery-backed clock, /dev/misc/rtc, which
        # QEMU starts at a time of the test's
        add_disk_program_test(time_test time time "-DQEMU_ARGS=-rtc base=2031-02-03T04:05:06")
        # fsync() on a disk, while others look in the same volume
        add_disk_program_test(fsync_test fsync fsync)
        # the application server on that screen: it draws it, follows the
        # keyboard and the mouse, which QEMU moves, and gives all of them
        # back when it is killed; with the PS/2 ones, and with USB ones on
        # UHCI
        add_test(NAME appserver_test COMMAND ${CMAKE_COMMAND}
            -DDISK=${image_dir}/syllable.img -DAFSCP=${host_dir}/afscp
            -DTALK=talk_appserver.sh -DWORK=${CMAKE_CURRENT_BINARY_DIR}/appserver_test
            -DTALK_ENV=MOVED=150,60 -P ${tests}/disk_program_test.cmake)
        add_test(NAME appserver_usb_test COMMAND ${CMAKE_COMMAND}
            -DDISK=${image_dir}/syllable.img -DAFSCP=${host_dir}/afscp
            -DTALK=talk_appserver.sh -DWORK=${CMAKE_CURRENT_BINARY_DIR}/appserver_usb_test
            -DTALK_ENV=MOVED=225,90 "-DQEMU_ARGS=-usb -device usb-mouse -device usb-kbd"
            -P ${tests}/disk_program_test.cmake)
        # Explicit target only. The benchmark stays out of the image and CTest.
        set(workbench ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/workbench)
        add_custom_command(OUTPUT ${workbench}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/disk_programs
            COMMAND ${SYLLABLE_CC} ${SYLLABLE_OPT} -Wall -pie -fPIE
                    -I${SYLLABLE_LIBS}/include -I${SYLLABLE_LIBS}/include/freetype2
                    -o ${workbench} ${tests}/workbench.c
                    -L${SYLLABLE_LIBS}/lib -lfreetype -lpng16 -lz
            DEPENDS ${tests}/workbench.c ${freetype_so} ${libpng_so} ${zlib_so}
                    ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
            VERBATIM)
        add_custom_target(disk_program_workbench DEPENDS ${workbench})
        # programs in C++, linked with the image's libsyllable.so.8
        foreach(name window desk crowd bitmap_access drawbench simdbench renderer appbench layoutbench layoutcheck scalebench blendbench damagebench fontbench framebench)
            set(program ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/${name})
            add_custom_command(OUTPUT ${program}
                COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/disk_programs
                COMMAND ${SYLLABLE_CXX_DYNAMIC} ${SYLLABLE_OPT} -Wall -I${SYLLABLE_LIBS}/include
                        -o ${program} ${tests}/${name}.cpp -L${SYLLABLE_LIBS}/lib -lsyllable
                        -Wl,--as-needed -lpng -ljpeg -lz
                DEPENDS ${tests}/${name}.cpp ${SYLLABLE_LIBS}/lib/libsyllable.so.8 ${libpng_so} ${libjpeg_so}
                        ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
                VERBATIM)
            add_custom_target(disk_program_${name} ALL DEPENDS ${program})
        endforeach()
        add_disk_program_test(renderer_test renderer renderer -DTALK_ENV=EXPECTED_RENDERER=SSE2)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/renderer
            APPEND DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/appserver/server/pixels.h
                ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/appserver/server/blend.h
                ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/appserver/server/scale.h
                ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/appserver/server/ddriver_mmx.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../appserver/appserver/server/mmx.h)
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/disk_programs/framebench
            APPEND DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/other/nightcourier/courier.h)
        set_property(TARGET disk_program_framebench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_fontbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_damagebench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_blendbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_scalebench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_layoutbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_appbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_simdbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        set_property(TARGET disk_program_drawbench PROPERTY EXCLUDE_FROM_ALL TRUE)
        # a program with a window on that server
        add_disk_program_test(window_test window window)
        add_disk_program_test(layout_test layoutcheck layoutcheck)
        add_disk_program_test(bitmap_access_test bitmap_access bitmap_access)
        # many programs with windows at the same time: the threads of the
        # server share the focus, the fonts, the pictures and the events
        add_disk_program_test(crowd_test crowd crowd)
        # the clock, the first application; desk counts how often it and the
        # server wake up
        add_disk_program_test(aclock_test desk aclock)
        # the terminal with a shell in it
        add_disk_program_test(aterm_test desk aterm)
        # the dock with the registrar: it starts the clock and switches to it
        add_disk_program_test(dock_test desk dock)
        # the start with the desktop, which init keeps running
        add_disk_program_test(desktop_test desk desktop -DDESKTOP=ON)
        # the login window, and what the session of a normal user can do
        add_disk_program_test(login_test desk login -DDESKTOP=ON)
        # the desktop program and the file browser
        add_disk_program_test(folders_test desk folders -DDESKTOP=ON)
        # the image viewer
        add_disk_program_test(aview_test desk aview -DDESKTOP=ON)
        # the settings
        add_disk_program_test(settings_test desk settings -DDESKTOP=ON)
        # their page for the users: one is added, logs in and is deleted
        add_disk_program_test(users_test desk users -DDESKTOP=ON)
        # their page for the network, with QEMU's DHCP server
        add_disk_program_test(network_test desk network -DDESKTOP=ON
            "-DQEMU_ARGS=-nic user,model=rtl8139,domainname=example.org")
        # the text editor
        add_disk_program_test(aedit_test desk aedit -DDESKTOP=ON)
        # the system monitor
        add_disk_program_test(sysinfo_test desk sysinfo -DDESKTOP=ON)
        # the admin service, which init starts for a program that asks it for
        # a task of root's, as an administrator or not
        add_disk_program_test(admin_test desk admin "-DQEMU_ARGS=-nic user,model=rtl8139,domainname=example.org")
        # the mice that the application server reads, moved by QEMU: the
        # PS/2 one, and a USB one on UHCI
        add_disk_program_test(mouse_ps2_test mouse mouse -DTALK_ENV=MOUSE=ps2)
        add_disk_program_test(mouse_usb_test mouse mouse -DTALK_ENV=MOUSE=usb
            "-DQEMU_ARGS=-usb -device usb-mouse")
        # and as a USB stick, where the kernel has to wait for its root
        add_test(NAME stick_boot_test COMMAND ${CMAKE_COMMAND}
            -DDISK=${image_dir}/syllable.img -DFSCK=${host_dir}/fsck.afs
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/stick_boot_test
            -P ${tests}/stick_boot_test.cmake)
        # The install library (system/sys/libinstall) puts the system that
        # runs on an empty disk; a program of the test calls it, from a CD.
        set(libinstall_dir ${CMAKE_CURRENT_SOURCE_DIR}/../libinstall)
        set(install_dir ${CMAKE_CURRENT_BINARY_DIR}/libinstall)
        add_custom_command(OUTPUT ${install_dir}/libinstall.a
            COMMAND ${CMAKE_COMMAND} -E make_directory ${install_dir}
            COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -c -o ${install_dir}/install.o ${libinstall_dir}/install.c
            COMMAND ${CMAKE_COMMAND} -E rm -f ${install_dir}/libinstall.a
            COMMAND ${CMAKE_AR} rcs ${install_dir}/libinstall.a ${install_dir}/install.o
            DEPENDS ${libinstall_dir}/install.c ${libinstall_dir}/install.h ${SYLLABLE_GCC} ${SYLLABLE_HEADER_FILES}
            VERBATIM)
        add_custom_command(OUTPUT ${install_dir}/install.iso
            COMMAND ${CMAKE_COMMAND} -E rm -rf ${install_dir}/cd
            COMMAND ${CMAKE_COMMAND} -E make_directory ${install_dir}/cd
            COMMAND ${MUSL_CC} ${SYLLABLE_OPT} -Wall -I${libinstall_dir} -o ${install_dir}/cd/install
                    ${tests}/install.c ${install_dir}/libinstall.a
            COMMAND xorriso -as mkisofs -quiet -R -uid 0 -gid 0 -o ${install_dir}/install.iso ${install_dir}/cd
            DEPENDS ${tests}/install.c ${install_dir}/libinstall.a ${SYLLABLE_HEADER_FILES}
            VERBATIM)
        add_custom_target(install_test_cd ALL DEPENDS ${install_dir}/install.iso)
        find_program(FSCK_FAT fsck.fat REQUIRED)
        add_test(NAME install_test COMMAND ${CMAKE_COMMAND}
            -DDISK=${image_dir}/syllable.img -DISO=${install_dir}/install.iso
            -DFSCK=${host_dir}/fsck.afs -DFSCK_FAT=${FSCK_FAT}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/install_test
            -P ${tests}/install_test.cmake)
    else()
        message(STATUS "No mtools, dosfstools or sfdisk: the disk that starts by itself is not made")
    endif()
    add_test(NAME own_disk_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DDISK=${image_dir}/root.afs -DFSCK=${host_dir}/fsck.afs
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/own_disk_test
        -P ${tests}/own_disk_test.cmake)
    # The power is cut while the system writes to the disk.
    add_test(NAME power_cut_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DDISK=${image_dir}/root.afs -DFSCK=${host_dir}/fsck.afs
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/power_cut_test
        -P ${tests}/power_cut_test.cmake)
    # The power is cut while the cache writes a file whose size the journal
    # has, over blocks of a deleted file.
    add_test(NAME power_cut_order_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DDISK=${image_dir}/root.afs -DFSCK=${host_dir}/fsck.afs
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/power_cut_order_test
        -P ${tests}/power_cut_order_test.cmake)
    # The system puts itself on a disk, as an installer will.
    add_test(NAME disk_install_test COMMAND ${CMAKE_COMMAND}
        -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel/kernel.so
        "-DMODULES=${RELEASE_MODULES}"
        -DIMAGE_ROOT=${image_dir}/root
        -DAFSCP=${host_dir}/afscp -DFSCK=${host_dir}/fsck.afs
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/disk_install_test
        -P ${tests}/disk_install_test.cmake)
endif()

# The Debug kernel is the slower one (KASAN, -O0 and the checks of
# kernel/debugcheck.c), above all with four processors: its tests that boot
# a system wait twice as long (kernel/tests/run_qemu.sh, image_talk.sh). Its
# cost is not a concern (docs/kasan.md).
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    get_property(all_tests DIRECTORY PROPERTY TESTS)
    set_tests_properties(${all_tests} PROPERTIES ENVIRONMENT SYLLABLE_TEST_TIME_SCALE=2)
endif()
