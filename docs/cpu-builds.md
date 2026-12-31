# Building the two 32-bit profiles

Stage 1 covers the toolchains and build directories. Both profiles use the
`i386-linux-musl` ABI. The [common i686 kernel and modules](cpu-stage2.md) use the build host's
GCC with general registers only. Hardware support is tracked in open item 101.

| Profile | Default user code | Renderer |
| --- | --- | --- |
| `i686` | `-march=i686`, x87, no automatic MMX or SSE | Chooses accelerated operations at runtime |
| `sse2` (default) | `-march=x86-64` in 32-bit mode, as in the original cross compiler | Same selection code |

Both use generic tuning and optimize Release programs with `-O3`. Each
profile has its own musl, GCC, libgcc and libstdc++. Both retain the existing
MMX paths for conversions, blending and glyphs. Both can select SSE2 for
[opaque rectangles](renderer.md), [scaling](renderer-scaling.md) and
[blending and text](renderer-blending.md). Installing an image installs
only one set of libraries.

## Instruction sets for the planned 64-bit port

Keep the existing SSE2 build. For the shared optimized x86_64 target,
**SSE4.2 is the common ceiling** for the Pentium Silver N6000 and Xeon
E5-2697A v4. A machine such as the Phenom II X6 can use the SSE2 path.
The two 32-bit profiles above stay as they are.

For the software renderer, benchmark SSSE3 byte shuffles first. Try
SSE4.1 where it simplifies the pixel operations. Check the output against
the existing renderer and measure the gain before retaining a faster path.

Keep AVX2 and later extensions out of the shared target. Select optional
implementations at runtime only when both the processor and the OS support
the instructions and register state they need. Add the necessary kernel
and runtime support for AVX2 and its successors as part of the port.
That includes enabling the required extended state, preserving it across
context switches and signal delivery, and exposing usable features to user
code. Keep dispatch and fallback code safe on the baseline CPU.

## Building from the repository root in Arch Linux

Choose a build root on a Linux filesystem. The scripts rebuild their own
profile's installation under that root. Source archives in `dl/` are shared.
The source preparation commands below are needed once for both profiles.

```sh
deps=$HOME/toolchains
tools/fetch-bash.sh "$deps"
tools/fetch-toybox.sh "$deps"
tools/fetch-libs.sh "$deps"
tools/fetch-tzdata.sh "$deps"
```

Use fresh build directories. The former `MUSL_PREFIX` and
`SYLLABLE_GCC_PREFIX` options are replaced by the common root and profile.
Run the following loop with `set -e` in a script, or run the commands for
one profile at a time.

```sh
for cpu in i686 sse2
do
    tools/build-musl.sh "$deps" "$cpu"
    tools/build-gcc.sh "$deps" "$cpu"
    build="$HOME/build-$cpu"
    cmake -S system/sys/kernel -B "$build" -G Ninja \
        -DSYLLABLE_TOOLCHAINS="$deps" -DSYLLABLE_CPU="$cpu" \
        -DSYLLABLE_BASH_SOURCE="$deps/bash-5.3" \
        -DSYLLABLE_TOYBOX_SOURCE="$deps/toybox-0.8.15" \
        -DSYLLABLE_LIBS_SOURCE="$deps" \
        -DSYLLABLE_TZDATA_SOURCE="$deps/tzdata2026f"
    cmake --build "$build"
    ctest --test-dir "$build" -R '^(hello|cxx|image|renderer)_test$' --output-on-failure
done
```

The images are `image/syllable.img` and `image/syllable.iso` under each
build directory. For subsequent changes rerun the build and tests only.
For Debug use separate directories and add `-DCMAKE_BUILD_TYPE=Debug`.
Omitting the toolchain root configures a kernel-only build.

CMake checks the installation markers, the compiler's sysroot and the
default CPU macros of both compiler drivers. It rejects a change of CPU
profile in a configured desktop tree because the library sub-builds cache
their own compiler paths. A normal QEMU test uses the default virtual CPU.
Run on older models separately before drawing conclusions about old PCs.

[Stage 3](cpu-stage3.md) covers the userspace instruction checks, JPEG
dispatch, renderer tests and comparative measurements. The build host
needs `patch` for the private libjpeg source copy.

## Compatibility tests

[Stage 4](cpu-stage4.md) groups the older CPU and modern CPU checks into
one boot per model in ordinary Release builds. Use `ctest -LE cpu-release`
for a shorter local run and `ctest -L cpu-release` for the extra checks.
Run `sh tools/test-cpu-profiles.sh ~/build-i686 ~/build-sse2` to exercise
the applications from each build on the other installed system. It wants
the same kernel in both, and a kernel holds the time of its build, so give
both builds one time first, as CI does:
`export SOURCE_DATE_EPOCH="$(git log -1 --format=%ct)"`.

## Stage 1 checks

Both Release builds produced identical kernel binaries and retained MMX
in the display driver. On QEMU's default CPU both profiles selected SSE2.
The i686 image passed the C++, JPEG, shell, renderer and desktop tests
on Pentium II, Pentium III and Pentium II with MMX and FXSAVE disabled.
All three selected the fallback for opaque rectangles.

The i686 image contains some specialized code that requires SSE2. In
the display driver all XMM register references were in the explicit SSE2
functions. Libjpeg also includes SIMD code. GCC 16.2 builds 14 libgcc
helpers for half-precision and bfloat16 operations that use XMM registers.
The i686 compiler rejected a float-to-`_Float16` conversion without
`-msse2`. No other ELF file in the installed i686 tree imported those
helpers. Keep such operations inside CPU-checked functions and check
the call sites when updating GCC or adding applications.
