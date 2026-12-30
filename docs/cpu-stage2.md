# Stage 2. A common i686 kernel

Both [32-bit profiles](cpu-builds.md) use the same kernel and modules.
Compile them with `-m32 -march=i686 -mtune=generic -mgeneral-regs-only`.
The build host's GCC supplies the same 32-bit libgcc archive for both.
`kernel_instructions_test` inspects the final kernel and modules including
the linked helpers. It allows state management in the FPU routines and
rejects floating-point arithmetic, SIMD registers and selected newer
instructions. An injected module with an XMM operation failed this check.
Review new assembly and feature gates separately.

## Startup

The minimum CPU has CPUID, an x87 FPU, TSC, CMPXCHG8B and CMOV. MMX, FXSR
and SSE are optional. The boot processor establishes the capabilities that
all online processors must support. Each secondary processor checks its own
CPUID before enabling the state format. A processor that cannot support the
advertised features, RDRAND when used, or the boot CPU's MXCSR mask stays
offline. Extra features on one processor do not raise the system baseline.
[Stage 3](cpu-stage3.md) also requires matching RDRAND and RDSEED flags
because C++ code can select them using local CPUID before migration.

The kernel passes usable capabilities to musl in `AT_HWCAP` using the i386
CPUID leaf 1 EDX bit positions. The Syllable system information call keeps
its own bit numbering. This adds eight bytes to the initial process stack.
No CPUID or feature selection was added to context switches or drawing.

The installed file `/etc/cpu-profile` contains `i686` or `sse2` and a newline.
The kernel checks the mounted root before starting init. A missing or
unrecognized profile on a populated image stops startup. A kernel-only
test without init keeps the original missing-root diagnostic. Rebuild
the image when upgrading from Stage 1. Copying an old root without its
profile or changing the label by hand cannot convert the installed code.

## Floating-point state

The scheduler saves live registers on switch-out and restores them on first
use. Fork and thread creation use the same snapshot operation, with local
interrupts disabled around the dirty check and save. Exec discards the old
state. Returning from a signal discards the handler's state even when the
interrupted thread had never used the FPU. The saved x87 tag word accounts
for the stack top, legacy frames carry the x87 magic, and restoring an
extended frame masks MXCSR using the processor's supported bits.

Run `ctest -R 'kernel_instructions|cpu_state|cpu_reject'` in each build.
The static and dynamic tests check libc rounding, register values across
yields, signals, fork and exec. Eight workers count changes of APIC ID.
The i686 tests include Pentium II with MMX and FXSR disabled, Pentium II
and Pentium III. The SSE2 disk rejection test runs on Pentium III.

The selected QEMU tests passed on i686 Release (31), SSE2 Release (29)
and SSE2 Debug with KASAN (10). Both Release installations booted from
the new disk with the expected profile. Missing and malformed profiles
stopped startup on test CDs before init. Both profiles passed the static
and dynamic CPU state tests on Hyper-V with observed CPU migrations.

## Release measurements against 8dbc64939

Two CPUs, 512 MiB and the SSE2 image. Kernel size went from 686,844 to
688,292 bytes (+0.21%). The ISO grew by 2,048 bytes. The two profiles
produced byte-identical kernels. This comparison measures the kernel
change, with the same guest benchmark binaries in each pair.

Boot times are host observations. QEMU took a median 6,064 ms before and
5,452 ms after from launch to the text shell prompt across four boots per
build. Startup varied from 4.8 to 6.1 seconds, so the apparent improvement
is uncertain. On Hyper-V Generation 1 the interval from first bootloader
serial output to the shell was 1,914 ms before and 1,902 ms after over
three boots each. These intervals have different starting points.

The table gives median milliseconds per batch. QEMU used 2,000 pipe
round trips between threads, 500,000 uncontended POSIX semaphore or mutex
pairs, 32 fork/exit/wait cycles and the usual drawing batches. A round
trip includes pipe I/O and scheduling. It does not isolate a single
context switch. Hyper-V used ten times each batch size for timer resolution.

| Workload | QEMU before | QEMU after | Change | Hyper-V before | Hyper-V after | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Integer handoff | 245.024 | 245.085 | +0.02% | 103.025 | 101.021 | −1.95% |
| x87 handoff | 296.396 | 301.831 | +1.83% | 117.049 | 115.043 | −1.71% |
| SSE2 handoff | 296.610 | 300.728 | +1.39% | 117.027 | 115.055 | −1.69% |
| Semaphore | 134.763 | 131.845 | −2.17% | 124.046 | 124.044 | <0.01% |
| Mutex | 58.016 | 57.725 | −0.50% | 86.023 | 86.030 | +0.01% |
| Fork and wait | 56.052 | 57.175 | +2.00% | 137.042 | 133.057 | −2.91% |
| Small fills | 77.168 | 77.067 | −0.13% | 33.995 | 33.985 | −0.03% |
| Small copies | 59.846 | 60.123 | +0.46% | 40.001 | 39.020 | −2.45% |
| Large copies | 65.655 | 65.339 | −0.48% | 72.045 | 72.026 | −0.03% |
| Move and redraw | 226.535 | 224.223 | −1.02% | 168.081 | 167.040 | −0.62% |

QEMU used rounds 1 through 6 on four boots, 24 samples per build. Round
zero warms up. The serial harness could truncate the last line when it
sent the next command, so round 7 was excluded across both builds.
The initial Hyper-V comparison used 42 samples per build. Short batches
moved by about one clock tick, including SSE2 handoffs (11.009 to 12.002 ms),
mutexes (8.008 to 9.002 ms) and fills (3.708 to 3.984 ms). These exceeded
5%. The longer repeat above used 21 samples per build, rounds 1 through 7
in three pairs ordered before/after, after/before, before/after. None of
those regressions persisted.

Use `sh tools/benchmark-cpu.sh ~/build-i686 4` and
`sh tools/benchmark-drawing.sh ~/build-sse2 4` for the individual QEMU
workloads. For direct comparisons keep a copy of the i686 static cpubench
and the SSE2 drawbench and put them on both text-mode disks. Run cpubench,
start the appserver, wait four seconds, then run drawbench. Use
`tools/hyperv-run.ps1` with two CPUs and pass `long` to both guest programs
for the longer runs. See also [the rendering measurements](renderer.md).
