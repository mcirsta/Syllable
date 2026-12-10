# How we develop

**Status:** adopted 2026-12-05. Goal: a real OS, developed like humans develop one, without AI over-engineering.

1. **Run first.** Write no new code until the previous step builds and runs. "Done" means it compiled and booted in QEMU, and the serial log shows it working.
2. **Make small changes.** Each commit covers one concern and is small enough to review in one sitting (as a guide, a few hundred lines of hand-written code). The assistant works semi-autonomously: it makes small, proper fixes and commits them locally without showing each diff, and reports a short summary. It still stops and asks before a bigger rework, a design choice, removing or importing code in bulk, or pushing anywhere.
3. **Import in two commits.** An imported OpenBSD or NetBSD driver arrives first unmodified, with its upstream path and revision in the commit message. The Syllable adaptation follows as a separate commit.
4. **Match the existing code.** Follow the codebase's own C style, naming (`nCount`, `psThread`) and error handling. Edit existing code rather than wrapping it in new layers.
   - **Fix compiler errors properly.** When code fails to build with current GCC or clang, fix the cause, with a small rework if that is what it takes. No hacks to get it compiling: no warning suppression, no casts that hide the problem, no `-fpermissive`-style flags, no `#if` around broken code. Consult the owner before any bigger rework.
   - **No flags that cover for problems in the code.** Remove compiler flags that hide, or can hide, code defects (for example `-fno-optimize-sibling-calls`, `-w`, `-fpermissive`), and fix the code instead. **Exception, decided by the owner:** the kernel and drivers keep `-fno-strict-aliasing`. It selects the C dialect kernel code is written in (Linux and the BSD kernels do the same), and imported drivers assume it. **Removing it is planned for later**, once the system boots and has tests; it is not part of milestone 1. Keep only flags the target requires (freestanding, no PIC, 32-bit, no FPU/SSE code in the kernel, stack alignment the kernel's ABI depends on). Each kept flag gets a one-line reason in the CMake file.
5. **Build only what is needed now.** Add no options, plugin points, abstraction layers or configuration for needs we don't have yet.
6. **Keep comments short.** A comment explains *why*, briefly. Open questions go to issues, not into the code.
7. **Keep documents short.** Decision records are a few paragraphs. The owner makes design choices from presented options.
8. **Use AI agents to research and review, not to write in bulk.** Multi-agent workflows are for research, audits and cross-checks. Code is written one reviewed change at a time.
   - Adversarial review is welcome, but only on **small diffs that already build and boot**.
   - Reviewers **report**; no agent applies fixes automatically. Confirmed fixes become an ordinary small commit that the owner reads.
   - A finding adds code only with a **concrete failure scenario on Syllable**. "Could theoretically race" is not enough.
   - Workflows are requested per task (for example by saying "ultracode"), not left on as a standing default.
9. **Test what matters.** QEMU boot plus serial-log checks in CI, plus the budgets from [lightweight-policy.md](lightweight-policy.md). Unit tests only where they pay off (ELF relocations, on-disk filesystem structures, ring buffers).
10. **Keep the owner able to understand it.** Explain subsystems and point to the code rather than generating around it.
11. **Debugging aids stay out of the normal build.** A checker, a tracer or extra logging is a CMake option that is off by default, and all of its code and data is behind the one macro that the option defines, so the kernel that is used contains none of it. Tools that only the tests use change nothing in the kernel.
