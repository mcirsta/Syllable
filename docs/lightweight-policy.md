# Syllable lightweight policy

**Status:** adopted project policy (2026-12-05).

Syllable is a **lightweight desktop OS**. Staying small, simple and fast is a
goal of the project, not a side effect, and it outranks feature count. Every
change is judged by what it costs, not only by what it adds.

## Principles

1. **Implement shared things once.** Put drawing, font rendering, text shaping,
   clipboard, MIME types and similar services in the kernel, the appserver or a
   shared library, never in each app. This is why native apps can be a few
   hundred lines.
2. **Keep the toolkit thin.** libsyllable uses the C++ standard library
   directly. It gets no meta-object system, no containers or strings of its own,
   and no general reflection layer. New classes have to justify their size.
3. **Justify every dependency.** A new third-party library needs a short written
   note in the change: what it is for, its size cost, and why nothing smaller or
   already present will do. Prefer small, focused C/C++ libraries. Vendored code
   lives under `third_party/` with its version pinned.
4. **Load lazily and wait on events.** Drivers, services, translators and
   plugins load on first use (keep the lazy devfs driver loading). Add no
   always-on daemon unless something needs it at every boot. Never poll: wait on
   ports, semaphores or interrupts. Existing polling loops, such as the Looper's
   500 ms wakeup and the mediaserver's `snooze()` loop, are bugs to remove.
5. **Keep the fast path fast.** New capabilities must not slow down the common
   case:
   - compositing keeps the direct-draw path for opaque windows;
   - the software renderer stays first-class next to any GPU path;
   - hardening is chosen for low overhead.
6. **The base system stands alone.** The core OS and the standard desktop apps
   are native C/C++ on libsyllable. Qt, Slint, Rust apps, Wisp's Qt front end
   and other large stacks are optional add-ons. The base system must never
   depend on them.
7. **Delete, don't accumulate.** Remove dead code, unused drivers, duplicate
   stacks and legacy paths once they are replaced. Git history keeps them.
8. **Limit hardware scope on purpose.** Support virtual machines (virtio) and
   common modern hardware well rather than many devices badly.
9. **Use simple tooling.** Write only C and C++. Use current GCC and/or clang and
   CMake. Do not use exotic languages or build tools for the OS itself.

## Budgets and measurement

Lightness is measured, not asserted.

- **Baseline.** Once the original system boots after the modern-toolchain
  rebuild (milestone 1), record these numbers in QEMU on a fixed configuration:
  - boot time to the desktop;
  - idle RAM after login;
  - installed image size;
  - cold start time and memory of a reference set of native apps (desktop, file
    browser, terminal, text editor);
  - sizes of the kernel, appserver and libsyllable binaries.
- **Budgets.** Those numbers become the starting budgets in
  `docs/budgets.md`.
- **CI.** Check deterministic Release sizes on every change. Run the
  [performance benchmarks](budgets.md) manually, outside normal CI
  (owner decision, 2026-12-30).
- **Regressions.** A regression above **5%** on any budget blocks the change
  unless the change states the reason and a maintainer accepts it explicitly. An
  accepted increase updates the budget, with the reason recorded next to it.
- **Haiku.** Staying lighter than Haiku is a guiding aim, not a measured
  target. We do our best, take the lightest workable design, and expect to
  stay under Haiku unless our goals change and force otherwise. Formal
  comparisons against Haiku are optional and not required.

## How to apply

- In design discussions, give the cost along with the benefit:
  - lines of code;
  - binary size;
  - RAM;
  - startup time;
  - new dependencies.
- If two designs are close, take the smaller one.
- If a feature is only possible with a heavy dependency, make it an optional
  package, not part of the base system.
