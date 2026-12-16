# Syllable restart

Restarting development of Syllable OS. This repository is a fork of
github.com/SyllableOS/Syllable (roughly 0.6.7 despite the `Makeconf` version
string).

## Project rules

- **Lightweight is a deliberate policy.** Read and follow
  [docs/lightweight-policy.md](docs/lightweight-policy.md) for every design and
  code change:
  - shared services over per-app code;
  - a thin toolkit;
  - every dependency justified;
  - lazy loading and no polling;
  - budgets measured, with regressions over 5% blocked.
- **How we develop.** Follow [docs/development-practice.md](docs/development-practice.md):
  - run first, with nothing new until the previous step builds and boots;
  - small reviewed commits;
  - group changes and test them together whenever possible;
  - driver imports as an unmodified commit followed by an adaptation commit;
  - match the existing code style;
  - build only what is needed now;
  - agents for research and review, not bulk code.
- **Open items.** Every gap, limit or untested path goes into [docs/open-items.md](docs/open-items.md) in the commit that leaves it. An item leaves the list only when it is fixed or when the owner decides it is not going to be fixed. Read the list at the start of each step.
- **Latin scripts only, for now** (owner, 2026-12-15). Other scripts (Greek, Cyrillic, Arabic, Asian and so on) are not supported: that a font or a keymap for one is missing is no open item.
- **One user, for now** (owner, 2026-12-16). Accounts, login and file permissions stay, and so does everything that is per user already, but one user is assumed; full support for several users is a planned feature of low priority ([docs/planned-features.md](docs/planned-features.md), the list of what is wanted but not being worked on), no open item.
- **Parked:** the Slint bridge and `@syllable` style are an unbuilt draft kept outside this repository. Do not extend it until Syllable can run it.
- **Tooling:**
  - only C and C++ for the OS;
  - the kernel and its modules are C only and use no FPU (`fs/bfs`, the one C++ module, is set aside);
  - GCC only, the latest release (owner, 2026-12-12): the kernel with the build host's, user programs and their C++ library with a GCC built for i386-linux-musl;
  - CMake.
  - The Builder is removed; only its `packages/Syllable` (recipes and patches of the Syllable ports) is kept, as reference for milestone 2. No new Ruby, REBOL or Perl build scripts.
- **Milestone 1:** rebuild the original i386 kernel and system with modern
  tools, with no behaviour changes, and boot it in QEMU.
- **Build host:** Arch Linux in WSL2. Do not build on the Windows filesystem,
  which is case-insensitive.

- **Next step:** [docs/milestone-1.md](docs/milestone-1.md).
