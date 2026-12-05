# Syllable kernel (i386). Builds the same objects as the old Makefile.
cmake_minimum_required(VERSION 3.25)
project(syllable-kernel LANGUAGES C ASM)

find_program(NASM nasm REQUIRED)

set(SYS_INCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen)

# On an installed system <syllable/...> is a link to the atheos headers.
file(MAKE_DIRECTORY ${GEN_DIR}/include ${GEN_DIR}/objs)
file(CREATE_LINK ${SYS_INCLUDE}/atheos ${GEN_DIR}/include/syllable SYMBOLIC)

# The compiler's own freestanding headers (stdarg.h, stddef.h).
execute_process(COMMAND ${CMAKE_C_COMPILER} -m32 -print-file-name=include
                OUTPUT_VARIABLE CC_INCLUDE OUTPUT_STRIP_TRAILING_WHITESPACE)

add_library(kernel_flags INTERFACE)
target_compile_definitions(kernel_flags INTERFACE __KERNEL__ __BUILD_KERNEL__)
# Macros the Syllable GCC target predefines (gcc config/i386/syllable.h).
target_compile_definitions(kernel_flags INTERFACE __ATHEOS__ __SYLLABLE__ __INTEL__ _X86_)
target_include_directories(kernel_flags INTERFACE ${CMAKE_CURRENT_SOURCE_DIR} ${GEN_DIR})
target_include_directories(kernel_flags SYSTEM INTERFACE
    ${SYS_INCLUDE} ${GEN_DIR}/include)
# CMake removes the compiler's own include directory from include lists,
# so it is passed as an option.
target_compile_options(kernel_flags INTERFACE -isystem ${CC_INCLUDE})
target_compile_options(kernel_flags INTERFACE
    -m32                        # i386 kernel
    -ffreestanding -nostdinc    # no host libc, no host headers
    -fno-pic -fno-pie           # kernel is linked at a fixed address
    -fno-stack-protector        # no __stack_chk runtime in the kernel
    -fcf-protection=none        # no CET; the distro compiler enables it by default
    -mgeneral-regs-only         # kernel code must not use FPU/SSE registers
    -fno-strict-aliasing        # kernel C dialect; removal planned later (docs/development-practice.md)
    -fno-optimize-sibling-calls # from the old Makefile; under investigation, to be removed
    -O2 -Wall -Wstrict-prototypes -Wcast-align)
# Nothing in the kernel reads the unwind tables (.eh_frame). A Debug build
# keeps them for GDB.
target_compile_options(kernel_flags INTERFACE
    $<$<NOT:$<CONFIG:Debug>>:-fno-asynchronous-unwind-tables>)
if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    # The assembly entry code assumes a 4-byte aligned stack.
    target_compile_options(kernel_flags INTERFACE -mpreferred-stack-boundary=2)
else()
    target_compile_options(kernel_flags INTERFACE -mstack-alignment=4)
endif()

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)

# SMP startup code: real-mode binary, included by smp.c as a hex list.
add_custom_command(
    OUTPUT ${GEN_DIR}/objs/smp_entry.hex
    COMMAND ${NASM} ${CMAKE_CURRENT_SOURCE_DIR}/smp_entry.asm -o ${GEN_DIR}/smp_entry.bin
    COMMAND ${CMAKE_COMMAND} -DIN=${GEN_DIR}/smp_entry.bin -DOUT=${GEN_DIR}/objs/smp_entry.hex
            -P ${CMAKE_CURRENT_SOURCE_DIR}/bintohex.cmake
    DEPENDS smp_entry.asm bintohex.cmake
    VERBATIM)

set(ASM_SOURCES intel.s syscall.s)
# The old rules ran .s files through the C preprocessor.
set_source_files_properties(${ASM_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-x;assembler-with-cpp")

add_library(kernel_objs OBJECT
    ${ASM_SOURCES}
    cpuid.c descriptors.c kernel.c dbconsole.c ksyms.c init.c fork.c
    debug.c timer.c process.c threads.c sema.c msgport.c memory.c strace.c
    smp.c apic.c udelay.c fault.c exec.c pci.c pgroup.c kmalloc.c swap.c dma.c
    elf.c timecalc.c virt86.c irq.c array.c schedule.c psignals.c mman.c
    areas.c vmalloc.c pagefault.c bcache.c bcalloc.c vesa_gfx.c random.c
    devices.c config.c ptrace.c save_i387.c resource.c version.c
    lib/ct_flags.c lib/ct_upper.c lib/ct_lower.c lib/vsprintf.c lib/string.c
    lib/strstr.c lib/qsort.c lib/gcc34_memcpy.c lib/strlcpy.c lib/strlcat.c
    vfs/vfs.c vfs/inode.c vfs/nodemonitor.c vfs/attributes.c vfs/flock.c
    vfs/root.c vfs/dev.c vfs/fifo.c vfs/pty.c vfs/aio.c
    net/core.c net/interface.c net/route.c net/ip.c net/udp.c net/tcp.c
    net/tcp_input.c net/tcp_output.c net/socket.c net/packets.c net/raw.c
    nls/nls_conv.c nls/nls_iso8859-1.c nls/nls_iso8859-2.c nls/nls_iso8859-3.c
    nls/nls_ascii.c nls/nls_utf16.c nls/nls_cp1250.c nls/nls_cp1251.c
    nls/nls_cp1255.c nls/nls_koi8-u.c nls/nls_koi8-r.c nls/nls_cp437.c
    nls/nls_cp850.c nls/nls_cp852.c
    ${GEN_DIR}/objs/smp_entry.hex)
target_link_libraries(kernel_objs PRIVATE kernel_flags)

# kernel.so is linked as the old Makefile did: ld with the kernel's own
# linker script, plus libgcc for the 64-bit division helpers.
execute_process(COMMAND ${CMAKE_C_COMPILER} -m32 -print-libgcc-file-name
    OUTPUT_VARIABLE LIBGCC OUTPUT_STRIP_TRAILING_WHITESPACE)
add_custom_command(
    OUTPUT kernel.so
    COMMAND ${CMAKE_LINKER} -m elf_i386 -T ${CMAKE_CURRENT_SOURCE_DIR}/kernel.lnk
            $<TARGET_OBJECTS:kernel_objs> -o kernel.so ${LIBGCC}
    DEPENDS kernel_objs $<TARGET_OBJECTS:kernel_objs> kernel.lnk
    COMMAND_EXPAND_LISTS VERBATIM)
add_custom_target(kernel ALL DEPENDS kernel.so)

# libkernel.so is what drivers link against. It only carries the names the
# kernel exports: one empty function per KSYMBOL line of ksyms.c. The kernel
# never loads it.
add_custom_command(
    OUTPUT ${GEN_DIR}/kernel.exports.c
    COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_CURRENT_SOURCE_DIR}/ksyms.c
            -DOUT=${GEN_DIR}/kernel.exports.c
            -P ${CMAKE_CURRENT_SOURCE_DIR}/ksyms_stub.cmake
    DEPENDS ksyms.c ksyms_stub.cmake
    VERBATIM)
# No host run path in what we link: these files run on Syllable.
set(CMAKE_SKIP_RPATH ON)
add_library(kernel_stub SHARED ${GEN_DIR}/kernel.exports.c)
set_target_properties(kernel_stub PROPERTIES OUTPUT_NAME kernel)
# -w: the stubs share names with compiler built-ins (memcpy, ...).
target_compile_options(kernel_stub PRIVATE -m32 -ffreestanding -w)
target_link_options(kernel_stub PRIVATE -m32 -nostdlib)

# A driver is a non-PIC shared object that needs libkernel.so. This is what
# the -kernel option of the old Syllable GCC produced.
add_library(kernel_module INTERFACE)
target_link_libraries(kernel_module INTERFACE kernel_flags kernel_stub ${LIBGCC})
target_link_options(kernel_module INTERFACE
    -m32 -nostdlib
    -Wl,--hash-style=sysv   # the kernel's loader reads .hash only
    -Wl,-z,notext)          # non-PIC code is relocated in place at load time

# Ethernet interface module (loaded by the kernel as a driver).
add_library(eth_if MODULE net/eth_interface.c net/arp.c)
set_target_properties(eth_if PROPERTIES PREFIX "" SUFFIX ""
    POSITION_INDEPENDENT_CODE OFF)
target_link_libraries(eth_if PRIVATE kernel_module)

# Behaviour test for lib/ and timecalc.c: the same sources and flags as the kernel, run as a
# static 32-bit Linux program (see tests/lib_test.c).
enable_testing()
add_executable(lib_test tests/lib_test.c timecalc.c
    lib/ct_flags.c lib/ct_upper.c lib/ct_lower.c lib/vsprintf.c lib/string.c
    lib/strstr.c lib/qsort.c lib/gcc34_memcpy.c lib/strlcpy.c lib/strlcat.c)
target_link_libraries(lib_test PRIVATE kernel_flags gcc)
target_link_options(lib_test PRIVATE -m32 -nostdlib -static)
add_test(NAME lib_test COMMAND lib_test)

# Boot test: kernel.so in QEMU with eth_if as a boot module, checked through
# the serial log.
add_test(NAME boot_test COMMAND ${CMAKE_COMMAND}
    -DKERNEL=${CMAKE_CURRENT_BINARY_DIR}/kernel.so
    -DETH_IF=$<TARGET_FILE:eth_if>
    -DLOG=${CMAKE_CURRENT_BINARY_DIR}/boot_test.log
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/boot_test.cmake)
