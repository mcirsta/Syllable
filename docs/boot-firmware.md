# Boot firmware: BIOS and UEFI

**Status:** decided by the owner, 2026-12-05.

- **32-bit (i386) Syllable stays BIOS-only.** It is never changed to require UEFI, and no UEFI work goes into it. It keeps booting through Multiboot.
- **64-bit (x86_64) Syllable boots from both BIOS and UEFI, using [Limine](https://github.com/limine-bootloader/limine).** Limine hands the kernel the same information on both firmware types: memory map, linear framebuffer, ACPI RSDP, started CPUs and boot modules. One hybrid image boots on both, including Hyper-V Gen1 (BIOS) and Gen2 (UEFI).

The [64-bit instruction set plan](cpu-builds.md#instruction-sets-for-the-planned-64-bit-port)
applies to both firmware types.

## Kernel rules for the 64-bit line

1. Never call firmware after boot. UEFI runtime services, if used at all, sit behind an optional interface.
2. Use only what the bootloader hands over and what ACPI describes.
3. Use hardware interfaces that work under both firmware types: APIC/IOAPIC, HPET or TSC, the ACPI reset register, and the CMOS RTC.

## Cost

- Kernel: about zero extra work compared with UEFI-only.
- Build: a Limine configuration and a hybrid image script.
- CI: two QEMU boot jobs, one with SeaBIOS (BIOS) and one with OVMF (UEFI).

Alternatives considered: GRUB2 with Multiboot2 (heavier to configure), and UEFI-only (drops older 64-bit machines and Hyper-V Gen1).
