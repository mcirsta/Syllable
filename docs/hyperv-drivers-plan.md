# Hyper-V synthetic device drivers: porting plan

**Status:** decided plan (2026-12-05; see "Decisions taken"), under way since 2026-12-16.

- **Done:** the VMBus, heartbeat and shutdown (`drivers/bus/vmbus`), the network card (`drivers/net/hvn`), the disks (`drivers/disk/hvs`), the mouse (`drivers/input/hv_mouse`, with the application server's `pointer` driver) and the screen (`drivers/graphics/hv_video`, with the server's driver of the same name). The machine speaks version 4.0 of the bus protocol, 5.0 of the network one and 6.2 of the disk one with Windows 10 LTSC 2021. `vmbus`, `scsi` and `hvs` are boot drivers and start before `ata_pci`, which leaves a disk alone that `hvs` has found; the boot disk is then `/dev/disk/scsi/hda`. The CD drive stays with the IDE driver: Hyper-V does not offer it on the bus. The network card came before the disk (owner, 2026-12-16). The screen's memory is the 64 MB of the emulated PCI video card (`1414:5353`), which is enough for all 13 modes that the host lists, up to 1920x1080, so the memory window of the bus, from ACPI, is not needed. The host asks to be told what has changed on the screen only while the machine's window is open. It keeps the last mode when the channel is closed, so the driver sets the boot loader's mode again for the console.
- **Next:** nothing: these were the ones the owner asked for (2026-12-16). What is left of the finished ones is item 180 in [open-items.md](open-items.md).
- **Different from the plan below:** the interrupt has a vector of its own from `request_vector()` (`kernel/irq.h`) and channel handlers run on the kernel's thread for deferred work; the drivers are C in the style of their source.

**Inputs:** desk research on FreeBSD, OpenBSD/NetBSD, Haiku, Linux and Microsoft sources, plus a read of the local Syllable tree. No code was compiled. Claims marked **(unverified)** were not checked against source.
**Policy:** [lightweight-policy.md](lightweight-policy.md). C/C++ only, every import justified, lazy loading, no polling, smallest clean implementation.

Paths in the form `kernel/...`, `include/...` and `appserver/...` are under `C:/proj/syllable/Syllable/system/sys/`.

### Did Haiku take its Hyper-V drivers from BSD?

No. Haiku does take many *network card* drivers from FreeBSD, through `src/libs/compat/freebsd_network`. Its Hyper-V stack is different: John Davis wrote it from scratch in 2026 under the MIT license, in C++ (the `bus_managers/hyperv` history is 9 commits by him, 2026-02-15 to 2026-03-22). No file has a FreeBSD header **(the review checked only the bus manager, not every Haiku Hyper-V file)**. The only FreeBSD link is that Haiku identifies itself to the host as a FreeBSD guest in `hyperv_cpu.h`, because it has no registered OS ID. Haiku has no netvsc and no synthetic video driver. The BSDs, however, do have complete BSD-2 Hyper-V stacks, and this plan takes most of its code from OpenBSD and NetBSD.

---

## 1. Goal and scope

Syllable should run well as a guest in **Hyper-V Generation 1** VMs on a Windows 10 Enterprise LTSC host. Generation 2 (UEFI) comes later.

Gen1 already boots Syllable on emulated devices: IDE through `bus/ata`, i8042 PS/2, VESA through v86 BIOS calls, and a legacy NIC (tulip). On Gen1 the synthetic drivers are therefore **lazy-loaded speed-ups and features**. On Gen2 there are no legacy devices, so storage, keyboard and video must be synthetic.

| Order | Device | Why this position |
|---|---|---|
| 0 | Hypervisor detection, hypercall page, SynIC | Everything else depends on it |
| 1 | VMBus bus manager | Every synthetic device is a VMBus channel |
| 2 | Heartbeat + shutdown | Smallest client (about 400 lines), proves the channel path end to end; Hyper-V Manager shows status and `Stop-VM` shuts down cleanly |
| 3 | storvsc (SCSI first) | Largest performance gain; reuses `bus/scsi` |
| 4 | netvsc | Synthetic NIC is much faster than the legacy NIC; Gen2 has no other NIC |
| 5 | Mouse + keyboard | Absolute mouse means no pointer capture in VMConnect; keyboard needed on Gen2 |
| 6 | Synthetic video | Native resolutions on Gen1; required on Gen2 (or GOP framebuffer) |
| 7 | Timesync, then KVP | Timesync is small. KVP needs kernel-to-user plumbing |

**Out of scope:** VSS (snapshot), hvsock, VMBus PCI passthrough (DDA/SR-IOV), dynamic memory balloon, the multi-channel, RSS, LRO and VF features of netvsc and storvsc, and STIMER-based tickless timekeeping (a separate scheduler project).

---

## 2. Source comparison

Licences: every BSD file checked is BSD-2-Clause, including OpenBSD's (none are ISC). Haiku is MIT. Linux is GPL-2.0-only. Line counts are physical lines (`wc -l`) or GitHub "lines" figures.

| Device | OpenBSD `sys/dev/pv` | NetBSD `sys/dev/hyperv` | FreeBSD `sys/dev/hyperv` (stable/14) | Haiku | Linux |
|---|---|---|---|---|---|
| **Core + VMBus** | `hyperv.c`+2 headers, **2,612**, C. i386 incomplete: an `#else /* __i386__ */` inline-asm hypercall exists, but there is no IDT stub or vector, and i386 GENERIC has `pvbus` but no `hyperv`/`hvs`/`hvn` (checked). Offers VMBus WIN10 (4.0), WIN8.1, WIN8, WIN7, WS2008. Programs the SINT with AutoEOI | about 4,990, C, largely a port of OpenBSD's code (Belopuhov copyright in `vmbus.c`). **Official i386** (`i386/vector.S` `IDTVEC(intr_hyperv_hypercall)` under `NHYPERV > 0`, 32-bit hypercall in `arch/x86/x86/hyperv.c`). Offers WIN8.1, WIN8, WIN7, WS2008 only | about 6.4k .c/.S + about 61 KB headers. i386 on stable/14 and 15; removed on main in commit d7deefe (2026-12-01). newbus, kobj, taskqueue, CAM | 3,679, **C++**, MIT. i386 hypercall stub. WS2008→WS2022. BeOS-style bus manager and device API, closest to Syllable | about 9.6k + about 6k headers/arch, GPL-2. Too coupled to Linux |
| **storvsc** | `hvs.c` **948**, BSD-2. scsi_xfer midlayer. Protocol WIN10 0x602 down to WIN6 0x200. Attaches to the `scsi` **and `ide`** channels (1 LUN for IDE, 64 for SCSI) | `hvs.c` 1,130 (port of OpenBSD) | 2,542, CAM + busdma throughout | 1,522, C++ SCSI SIM. Gen1 IDE path off (`isIDE = false`) | 2,259, GPL-2 |
| **netvsc** | `if_hvn.c`+headers **2,146**. Single queue, NVSP v5/v4, checksum offload | 5,505, multi-queue | about 9.5k (`if_hn.c` 7.7k); the core `hn_nvs`+`hn_rndis` is about 1.8k | **none** | about 8.3k, GPL-2 |
| **Heartbeat / shutdown / timesync** | `hypervic.c` 1,392, a single file with KVP | **Split files**: `vmbusic` 585 + heartbeat 198 + shutdown 233 + timesync 338 | about 860 + `vmbus_ic` | 955, heartbeat + timesync only | `hv_util.c` 814 |
| **KVP** | inside `hypervic.c` (starts near line 770) | absent (`hvkvp.c` is a 404) | `hv_kvp.c` 905 + userland daemon (not surveyed) | none | 828 + daemon |
| **Keyboard** | none | `hvkbd.c` **636**, BSD-2 (Microsoft copyright), derived from FreeBSD `hv_kbd.c`; feeds wskbd. The host itself sends set-1 makecodes with E0/E1/BREAK flags | 1,385, kbd(4) | 727, C++ | 437, GPL-2 |
| **Mouse (HID)** | none | none | `hv_hid.c` 565, needs hidbus/hms | 979 + Haiku HID parser, MIT | 741, GPL-2 |
| **Synthetic video** | none | `genfb_vmbus.c` 199: Gen2 firmware FB only, no synthvid protocol | none (review D39395 WIP, about 727 lines, licence unverified) | none | `hyperv_drm` about 1.2k, GPL-2 (`hyperv_fb`, about 1.4k lines, was deprecated in 2025-10; its removal patch was posted 2025-12-27 and merged for Linux 7.0-rc1) |

Protocol references for anything written fresh:
- **Microsoft OpenVMM** (MIT) host-side protocol crates: `vmbus_core/protocol.rs`, `storvsp_protocol`, `netvsp_protocol`, `hyperv_keyboard_protocol`, `uidevices` mouse/video `protocol.rs`, `hyperv_ic_protocol`. <https://github.com/microsoft/openvmm>
- **TLFS** for the hypervisor layer (CPUID, MSRs, hypercalls, SynIC). <https://learn.microsoft.com/en-us/virtualization/hyper-v-on-windows/tlfs/tlfs>
- VMBus and the device protocols have **no public Microsoft specification**.

### Primary source per device

The project's driver strategy is to port drivers natively, one at a time, from OpenBSD or NetBSD. Mouse and synthetic video have no OpenBSD or NetBSD source, so they are written new. The owner's choices are under "Decisions taken" at the end of this document.

| Device | Primary | Also used | Justification |
|---|---|---|---|
| Hypervisor + VMBus core | **OpenBSD `hyperv.c`/`hypervreg.h`/`hypervvar.h`** (BSD-2, C) | **NetBSD** i386 hypercall and vector stub as the 32-bit reference. **Haiku** `hyperv_device_interface` as the model for the exported hook table. OpenVMM `protocol.rs` for message layouts | Smallest C core (2.6k). Already offers VMBus 4.0 (WIN10) for an LTSC host. Haiku fits Syllable's model best, but it is C++ and would need a C rewrite anyway; OpenBSD's code can be adapted instead |
| storvsc | **OpenBSD `hvs.c`** | Haiku `HyperVSCSIProtocol.h` for checking. Linux `STORAGE_CHANNEL_EMULATED_IDE_FLAG` handling as reference only | 948 lines. scsi_xfer maps directly onto Syllable's `SCSI_host_s`. Already handles the `ide` channel |
| netvsc | **OpenBSD `if_hvn.c`** + `if_hvnreg.h` + `ndis.h` | FreeBSD `hn_nvs.c`/`hn_rndis.c` when a protocol detail is unclear | About a fifth of FreeBSD's size. Single queue, which suits the lightweight policy |
| Heartbeat / shutdown / timesync | **NetBSD** `vmbusic.c`, `hvheartbeat.c`, `hvshutdown.c`, `hvtimesync.c` | OpenBSD `hypervic.c` | One small file per service; they share a single `hv_util` driver image |
| KVP | **OpenBSD `hypervic.c`** KVP part | FreeBSD `hv_kvp.c` | OpenBSD fills some values by walking the ifnet list in the kernel, so it may need less userland plumbing than FreeBSD's daemon-based design **(how much it still needs from userland is unverified)** |
| Keyboard | **NetBSD `hvkbd.c`** | Haiku `HyperVKeyboardProtocol.h` | 636 lines. Its set-1 output feeds Syllable's existing scancode tables directly |
| Mouse | **New code** about 400 lines with a fixed-layout HID report parser | Message layout from Haiku `HyperVHIDProtocol.h` (MIT) and FreeBSD `hv_hid.c` (BSD-2). OpenVMM `uidevices/mouse/protocol.rs` | No BSD driver works without hidbus. A full HID stack is not justified for one fixed device |
| Synthetic video | **New code** (kernel about 500 + appserver about 400 lines) | OpenVMM `uidevices/video/protocol.rs` (MIT) as the spec. Linux `hyperv_drm_proto.c` **read as documentation only, never copied** | No permissive implementation exists |

Linux code is not imported because it is heavier to port (the Linux driver model and larger files). Licence is not the reason: the kernel already links GPL-2 code (see §6), so GPL-2 Linux code would be compatible. Every needed protocol has a permissive source or OpenVMM.

---

## 3. Syllable kernel prerequisites

All additions are small, written from scratch or taken from BSD code, and compatible with both the LGPL-2 core files and the GPL-2 kernel as a whole. In the order needed:

| # | Facility | Missing today | Where to add it | Size |
|---|---|---|---|---|
| P1 | Public CPUID/MSR helpers | `rdmsr`/`wrmsr` live in the private `kernel/kernel/inc/intel.h` (about lines 272-291); `read_cpu_id()` in `kernel/kernel/cpuid.c` is static. Drivers copy the macros by hand (`drivers/cpu/acpi/acpi_pstate.c:50`, `drivers/hcd/agp_gart/nvidia/nvidia.c:47`) | New `include/kernel/cpu.h` with inline `cpuid()`, `rdmsr64()`, `wrmsr64()` | ~40 |
| P2 | Hypervisor detection | No check anywhere for CPUID.1:ECX[31] or leaves 0x40000000/1/3 | `init_cpuid()` in `kernel/kernel/cpuid.c`: set `g_bIsHyperV` and the 0x40000003 feature bits; export through `kernel/kernel/ksyms.c`. Verify signatures `"Microsoft Hv"` and `"Hv#1"`, and reject hypervisors that only imitate Hyper-V (Haiku checks feature bits to reject Xen and VirtualBox). Also keep leaf 0x40000004 EAX (the hints; bit 9 means "deprecating AutoEOI recommended"), and read `HV_X64_MSR_VP_INDEX` (0x40000002) on the BSP, because VMBus targets VP indexes, not APIC IDs | ~60 |
| P3 | **Local APIC vector API** | `request_irq()` (`kernel/kernel/irq.c`) accepts only 8259 IRQs 0..15, always does an 8259 mask/ack, never sends an APIC EOI, and complains about interrupts on non-boot CPUs. `set_interrupt_gate()` in `init.c` is static. There is no IOAPIC support | (a) Stub `hv_callback` in `kernel/kernel/syscall.s`, modelled on `smp_invalidate_pgt`, at a fixed vector (proposed 0xe0; check it is free beside 0xf0-0xf2). (b) `set_interrupt_gate()` call in `init_interrupt_table()`. (c) `request_apic_vector(int nVec, irq_top_handler*, irq_bottom_handler*, ...)` in `irq.c`, reusing the existing bottom-half queue and ending with `apic_eoi()`. Export it in `ksyms.c` | ~120 |
| P4 | Local APIC enabled on Hyper-V | `init_smp()` calls `setup_local_apic()` only if `init_apic()` succeeds; `disable_smp=true` skips it | `kernel/kernel/smp.c`: if `g_bIsHyperV`, always enable the BSP's local APIC (`setup_local_apic()` already leaves LVT0 as ExtINT, so the 8259 keeps working). Otherwise vmbus refuses to start and logs why | ~30 |
| P5 | Exports | `apic_eoi` (inline in private `inc/apic.h`), `sys_set_real_time` (`timer.c:221`) not exported | `ksyms.c` | ~10 |
| P6 | Absolute pointer input (appserver) | `appserver/appserver/server/input.cpp` handles only relative moves (`_CalculateMouseMovement` about line 56; `SetMousePos` builds a scaled delta) | Add an absolute-position field to `M_MOUSE_MOVED` that skips acceleration and is scaled 0..32767 to the screen bitmap size | ~60 |

**Nothing new is needed for:**
- **Memory.** RAM up to 1500 MB is mapped 1:1 (`init.c:836-841`; `virt_to_phys` is a cast in `include/kernel/linux_compat.h:109`). `get_free_pages(n, MEMF_CLEAR)` or `create_area(..., AREA_CONTIGUOUS)` plus `get_area_physical_address()` (as used in `drivers/audio/hda/hda.c:324`) give page-aligned, locked pages. A GPADL PFN list is `addr >> 12` per page. The hypercall page needs no NX handling, because paging is 32-bit non-PAE.
- **Deferred work.** IRQ bottom halves, `wakeup_sem()` from IRQ context (as in `ps2.c`), `spawn_kernel_thread`, semaphores, and one-shot timers (`create_timer`/`start_timer`, whose callbacks run in the timer IRQ and must not block).
- **Shutdown and time.** Shutdown reuses the ACPI power-button path (`drivers/bus/acpi/button.c` about line 116, `send_msg_x` to the appserver port), with `apm_poweroff` as fallback. Time uses `sys_SetTime` (`timecalc.c` about line 162) or `sys_set_real_time`.

**Total kernel/appserver change: about 320 lines.** It touches 7 files of the original kernel, and every change is additive.

---

## 4. Architecture

```
            Hyper-V host
                 | hypercalls (HvPostMessage, HvSignalEvent)   SINT2 -> vector 0xe0 (P3)
   +-------------v--------------------------------------------------------+
   | /system/drivers/dev/bus/vmbus   (bus manager "vmbus", version 1)    |
   |   hypercall page, SynIC (SIMP/SIEFP/SCONTROL/SINT2), version nego,  |
   |   offer list, GPADL, ring buffers, hook table VMBus_bus_s            |
   +---+-----------+------------+-----------+-----------+----------------+
       | storvsc   | netvsc     | hv_util   | hv_kbd    | hv_mouse  | hv_synthvid
       v           v            v           v           v           v
   bus/scsi     /dev/net/eth   appserver   /dev/keybd  /dev/input  /dev/graphics
   scan_host    NetQueue_s     power msg   (set-1)     (absolute)  + appserver driver
```

### 4.1 vmbus bus manager

- **Location:** `kernel/drivers/bus/vmbus/`, installed to `/system/drivers/dev/bus/vmbus`. `init_devices()` loads every bus manager at boot. `device_init()` returns an error when `!g_bIsHyperV`, so the image is unloaded at once and costs nothing on other machines.
- **Startup:** GUEST_OS_ID MSR (use a Syllable open-source ID following the TLFS encoding, not "FreeBSD"); hypercall page from `get_free_pages(1)`; SynIC on the **boot CPU only**. SIMP, SIEFP and SINT2 are per-VP MSRs, and only the BSP's are programmed; the APs leave their SynIC disabled. INITIATE_CONTACT's `target_vcpu` and every OPENCHANNEL's `target_vp` are set to the BSP's VP index (read from `HV_X64_MSR_VP_INDEX`, normally 0). This matches the boot-CPU-only assumption in Syllable's IRQ code: `handle_irq` prints an error for a hardware interrupt on any other CPU. INITIATE_CONTACT also needs the two monitor pages (from `get_free_pages`).
  Version order: try VMBus 4.0 (WIN10) first, then 3.0 (WIN8.1), then 2.4 (WIN8).
  - **Do not offer WIN7 (2.1) or WS2008 (1.3).** Below WIN8, the SIEFP bits do not say which channel fired, and the guest must scan a shared receive-interrupt page. That is a second code path that no Windows 10 host needs.
  - **Do not offer 5.x yet.** Version 5.0 and later require message connection ID 4 and the `msg_sint` field.
  - Current Linux offers 6.0 down to 4.0 (WIN10) and nothing older, so 4.0 works with a Windows 10 or Server 2019+ host.

  Then REQUESTOFFERS.
- **Hook table:** `get_busmanager("vmbus", 1)` returns `VMBus_bus_s`. The table is versioned: new fields are only appended, and the version number goes up. It follows the `USB_bus_s` add_driver pattern and Haiku's `hyperv_device_interface`:
  ```c
  typedef struct VMBus_bus {
      int  (*get_version)(void);                     /* negotiated VMBus protocol */
      status_t (*add_driver)(VMBus_driver_s *);      /* {class GUID, probe, remove}; resistant:
                                                        probe runs for past and future offers */
      void (*remove_driver)(VMBus_driver_s *);
      status_t (*open)(vmbus_chan *, size_t tx, size_t rx, vmbus_cb cb, void *data);
      void (*close)(vmbus_chan *);
      status_t (*send)(vmbus_chan *, uint16 type, const void *, size_t, uint64 xid, uint16 flags);
      status_t (*send_gpa)(vmbus_chan *, const vmbus_gpa_range *, int n, const void *, size_t, uint64 xid);
      int  (*recv)(vmbus_chan *, void *, size_t, size_t *len, uint64 *xid);
      status_t (*gpadl_create)(vmbus_chan *, void *buf, size_t, uint32 *handle);
      void (*gpadl_destroy)(vmbus_chan *, uint32 handle);
      uint64 (*ref_counter)(void);                   /* MSR 0x40000020, for timesync */
  } VMBus_bus_s;
  ```
- **Event-driven delivery, no polling:**
  - *Top half* (vector 0xe0): read the SIEFP event flags, test-and-clear each open channel's relid bit, and mark the channel pending. If the SIMP slot holds a message, copy it to a small queue, clear the slot, and write `EOM` when the message-pending flag is set. Return `IRQRET_RUN_BH`.
  - **EOI rule (corrected):** program SINT2 with AutoEOI, as OpenBSD and Linux do, **unless** CPUID 0x40000004 EAX bit 9 (deprecating AutoEOI recommended) is set.
    - With AutoEOI, the stub must **not** call `apic_eoi()`. The hypervisor has already EOIed the vector, and a second EOI would end whatever other interrupt is in service, for example the APIC timer at 0xf1.
    - Without AutoEOI, the stub calls `apic_eoi()` exactly once.
    - Linux's `sysvec_hyperv_callback` follows the same rule: it calls `apic_eoi()` only when that hint is set.
  - *Bottom half:* call each pending channel's callback. Callbacks must not block: they only drain the ring (for example netvsc RX into `enqueue_packet`, or storvsc completion followed by `wakeup_sem`).
  - *`vmbus` kernel thread*, woken by semaphore: handles management messages (OFFERCHANNEL, RESCIND, GPADL_CREATED, OPEN_RESULT), runs driver `probe()` calls, and anything that blocks.
  - The only spin wait is the boot-time wait for INITIATE_CONTACT's reply, before the thread exists. It has a timeout.
- **Latency without polling:**
  - A channel interrupt goes from vector 0xe0 to the top half, the bottom half and then the driver callback, with no timer anywhere in the path.
  - The host does not raise an interrupt while the guest has the ring's interrupt-mask set during draining. The unmask-and-check-again step below is therefore required, or a wakeup can be lost.
  - For channels with `monitor_allocated`, the guest signals the host through the monitor page instead of HvSignalEvent. The host batches those signals, which adds some latency, but the guest still does not poll.
- **Ring buffers:** the 4 KB control page plus a data area, 8-byte aligned packets with a trailing u64. Signal the host (HvSignalEvent) only on the empty-to-non-empty transition. Mask interrupts while draining, then unmask and check again. The interrupt-mask and pending-send-size fields are honoured to avoid host throttling.
- **Lazy child loading:** child drivers live under `/system/drivers/dev/<class>/hv_*` and load through the normal devfs lazy lookup. For drivers nobody looks up (hv_util, storvsc on a data disk), vmbus keeps a small built-in table `GUID → driver path` and loads the matching image **only when that offer arrives** (one `load_kernel_driver`-style call; the exact loader API is to be chosen when coding). Unknown GUIDs are only logged.

### 4.2 Child drivers and where they attach

| Driver | Attaches to | Contract |
|---|---|---|
| **hv_storvsc** (`kernel/drivers/disk/hv_storvsc/`) | `bus/scsi` as a `SCSI_host_s`, the same way as `drivers/disk/usb/usb_disk.c` | `queue_command()` turns `SCSI_cmd_s` into `VSTOR_OPERATION_EXECUTE_SRB`. The single `pRequestBuffer` becomes a GPA range (its page list, identity mapped), and the call blocks on a per-request semaphore woken by the completion callback. Then `get_busmanager("scsi",1)->scan_host()`. `bus/scsi` already provides `/dev/disk/scsi/...` nodes, partitions and CD-ROM. Phase 1 matches only the **SCSI** class GUID. The IDE class GUID is skipped while `bus/ata` owns those disks (§6) |
| **hv_netvsc** (`kernel/drivers/net/hv_netvsc/`) | `/dev/net/eth/hv_netvsc_N`, the same contract as `drivers/net/rtl8139/rtl8139.c` | NVSP init and version negotiation, NDIS version, RX/TX buffer GPADLs, RNDIS INITIALIZE / QUERY (`OID_802_3_PERMANENT_ADDRESS`) / SET (packet filter). `SIOC_ETH_START` stores the `NetQueue_s*`, `SIOCGIFHWADDR` returns the MAC, `write()` sends one frame through the chimney send buffer, and RX copies into `alloc_pkt_buffer()` + `enqueue_packet()`. Single channel, no offloads at first |
| **hv_util** (`kernel/drivers/misc/hv_util/`) | vmbus only | One image handling heartbeat, shutdown, timesync (later KVP) around a shared IC negotiation routine. Shutdown sends the power-button message to the appserver |
| **hv_kbd** | `/dev/keybd`-compatible read() format | Move `ConvertKeyCode` tables (`g_anRawKeyTab`/`g_anExtRawKeyTab`, `drivers/ps2/ps2.c` about line 208) to a shared header. Only one `keybd` node can exist: create it only when ps2 found no i8042 (Gen2), or teach `appserver/.../drivers/input/keyboard/keyboard.cpp` to open several nodes |
| **hv_mouse** | kernel node `input/hv_mouse` + new appserver input driver `drivers/input/hvmouse` | Fixed-layout parser (buttons, X, Y, wheel). Reports absolute 0..32767 through P6 |
| **hv_synthvid** | kernel node `graphics/hv_synthvid` + appserver `DisplayDriver` subclass | Kernel: version (WIN10 3.5, then WIN8 3.2); VRAM_LOCATION (Gen1: BAR0 of the emulated S3 PCI video device, vendor 0x1414, as the removed Linux `hyperv_fb` did. Current Linux `hyperv_drm` instead takes a fresh range from the VMBus ACPI `_CRS` MMIO window on **both** generations, and may overlap the firmware framebuffer. BAR0's size limits the resolution, so a large mode on Gen1 may need the ACPI path as well **(BAR0 size unverified)**. Gen2: VMBus MMIO range found through ACPI); SITUATION_UPDATE for mode set, DIRT messages through an ioctl; `IOCTL_GET_APPSERVER_DRIVER` returns `hv_synthvid`. Appserver: map VRAM with `create_area`/`remap_area` like `vesadrv.cpp`, use the software renderer, and send dirty rectangles from `UnlockBitmap`. That is event-driven, with no periodic refresh timer, unlike Linux `hyperv_fb` |

---

## 5. Milestones and acceptance tests

Each milestone ends with a **serial log** check (COM1 → named pipe) and a host-side PowerShell check.

| Milestone | Delivers | Acceptance test |
|---|---|---|
| **M-HV0** | P1-P5; vmbus image that detects Hyper-V, writes GUEST_OS_ID, enables the hypercall page and SynIC on the BSP, and fires vector 0xe0 | Log shows `Hyper-V detected, features=...`, `hypercall page @ 0x...`. A test HvPostMessage of an invalid message returns a hypervisor error code (proves the hypercall path). In QEMU without `hv-*` flags the image unloads with no other effect |
| **M-HV1** | INITIATE_CONTACT, REQUESTOFFERS, offer list | Log lists each offer (class GUID + name from the GUID table, relid) and the negotiated VMBus version. On Gen1 at least: IDE, heartbeat, shutdown, timesync, KVP, VSS, keyboard, mouse, video; plus SCSI and network if attached. Boot to desktop unchanged |
| **M-HV2** | GPADL, open/close, rings; hv_util heartbeat + shutdown | `Get-VMIntegrationService -VMName syl` shows Heartbeat `OK`; `Stop-VM -VMName syl` (no `-Force`) shuts Syllable down cleanly with a log entry |
| **M-HV3a** | storvsc read-only | Data VHDX on the SCSI controller appears as `/dev/disk/scsi/...`; `dd`-style read of the whole disk matches the image's SHA-256 computed on the host |
| **M-HV3b** | storvsc read-write | Mount, write and fsync a file, shut down, `Mount-VHD` on host (or run fsck in the guest) shows the data intact; a large copy is faster than the IDE disk |
| **M-HV4** | netvsc | `ifconfig` shows the synthetic NIC with the MAC that `Get-VMNetworkAdapter` reports; DHCP lease; `ping` the host/gateway; 10-minute `wget` with no stall |
| **M-HV5** | hv_mouse (+ P6), hv_kbd | In VMConnect the pointer moves without capture and lands exactly where the host cursor is, at both corners. hv_kbd: on a VM whose i8042 keyboard is disabled in Syllable (boot option), typing works, including E0 keys (arrows, right Ctrl) |
| **M-HV6** | hv_synthvid | `Set-VMVideo -VMName syl -HorizontalResolution 1920 -VerticalResolution 1080 -ResolutionType Single` **(Microsoft's cmdlet page does not limit it to Gen2; Gen1 behaviour is still unverified)**; the desktop runs at that mode; screen updates appear with no full-frame refresh (check the dirty-rect count in the log) |
| **M-HV7** | timesync, then KVP | Set the guest clock 1 hour wrong, reboot, and it is correct within 1 s after timesync. Step the clock only on messages with the SYNC flag (sent at boot and resume). Treat SAMPLE messages (sent every few seconds) as drift checks, and step only when the drift is above a threshold, so the clock does not jitter. KVP: `Get-VMNetworkAdapter -VMName syl | Select IPAddresses` shows the guest IP |
| **M-HV8** (later) | Gen2/UEFI | See §6 for the 64-bit UEFI loader problem |

### Test VM on Windows 10 LTSC (elevated PowerShell)

```powershell
# 1. Convert the QEMU raw/qcow2 image (run qemu-img wherever it is installed).
#    Dynamic VHDX is fine for Hyper-V.
qemu-img convert -p -O vhdx -o subformat=dynamic syllable.img C:\VMs\syl\boot.vhdx
qemu-img create  -f vhdx -o subformat=dynamic C:\VMs\syl\data.vhdx 2G     # SCSI test disk

# 2. Gen1 VM. Static RAM <= 1.5 GB because the kernel ignores RAM above 1500 MB.
New-VM -Name syl -Generation 1 -MemoryStartupBytes 1GB -Path C:\VMs -NoVHD
Set-VMMemory    -VMName syl -DynamicMemoryEnabled $false
Set-VMProcessor -VMName syl -Count 1                       # start single-CPU
Add-VMHardDiskDrive -VMName syl -ControllerType IDE  -ControllerNumber 0 -Path C:\VMs\syl\boot.vhdx
Add-VMHardDiskDrive -VMName syl -ControllerType SCSI -Path C:\VMs\syl\data.vhdx
Set-VMBios -VMName syl -StartupOrder @("IDE","CD","LegacyNetworkAdapter","Floppy")
Set-VM     -VMName syl -CheckpointType Disabled -AutomaticStopAction TurnOff

# 3. Network: legacy NIC (tulip) stays for fallback; the synthetic NIC is for M-HV4.
Get-VMNetworkAdapter -VMName syl | Remove-VMNetworkAdapter
Add-VMNetworkAdapter -VMName syl -IsLegacy $true  -SwitchName "Default Switch"
Add-VMNetworkAdapter -VMName syl                  -SwitchName "Default Switch"

# 4. Kernel log: COM1 -> named pipe. The kernel must log to serial (kernel option).
Set-VMComPort -VMName syl -Number 1 -Path \\.\pipe\syl-com1
Start-VM -Name syl

# 5. Read the pipe into the console and a file (Ctrl+C to stop).
$p = New-Object System.IO.Pipes.NamedPipeClientStream('.', 'syl-com1', [System.IO.Pipes.PipeDirection]::In)
$p.Connect(10000); $r = New-Object System.IO.StreamReader($p)
while ($null -ne ($l = $r.ReadLine())) { $l; Add-Content C:\VMs\syl\serial.log $l }

# Checks used by the milestones
Get-VMIntegrationService -VMName syl           # heartbeat / shutdown / timesync / KVP status
Stop-VM -VMName syl                            # M-HV2 graceful shutdown via IC
Get-VMNetworkAdapter -VMName syl | Format-List MacAddress, IPAddresses, Status
```

Each milestone should also boot in QEMU with no Hyper-V enlightenments, to prove the vmbus image unloads cleanly. **(Corrected)** QEMU does have a VMBus host implementation (`hw/hyperv/vmbus.c`, `-device vmbus-bridge`, and the `hv-balloon` VMBus device). The VMBus core of M-HV0 to M-HV2 (INITIATE_CONTACT, offers, GPADL, rings) can therefore also be tested in QEMU, although QEMU has no storvsc, netvsc or IC devices. The `hv-*` enlightenments and SynIC need the **KVM** accelerator (a Linux host, or nested KVM in WSL2). They are not available under TCG, and WHPX was not checked.

---

## 6. Risks

| Risk | Impact | Mitigation |
|---|---|---|
| **32-bit guest support** | Gen1 runs 32-bit guests. Microsoft's support matrix lists Gen2 as 64-bit only (32-bit Windows 10: Gen1 ✔, Gen2 ✖; checked on Microsoft Learn), and its UEFI firmware runs x64 loaders. Gen2 also has **no PIT, no 8259 PIC, no i8042, no S3 video and no PCI bus**, but Syllable's timer and IRQ code depend on the PIT and the 8259. Gen2 therefore also needs a local-APIC or Hyper-V STIMER tick and APIC-only interrupt routing, and Secure Boot must be turned off. A 32-bit kernel then needs an x86_64 EFI loader that leaves long mode and enters 32-bit protected mode, or GRUB `x86_64-efi` loading a multiboot kernel **(unverified)** | Gen1 first; treat the Gen2 loader as its own project (M-HV8) |
| **i386 code paths in donors** | OpenBSD's i386 Hyper-V path was never wired up. FreeBSD dropped i386 on main (d7deefe, 2026-12-01) | Use NetBSD's official i386 hypercall and vector code (`arch/x86/x86/hyperv.c`, `i386/vector.S`); pin FreeBSD references to `stable/14` |
| **Protocol negotiation** | The host may refuse old versions; NetBSD offers nothing newer than WIN8.1 | Offer VMBus 4.0 first (OpenBSD list), log the agreed version; per-device versions taken from OpenBSD (storage up to 0x602, NVSP 5/4) |
| **Gen1 boot disk must stay on IDE** | Gen1 boots only from IDE. Hyper-V offers the IDE disks again as storvsc channels, so `bus/ata` and storvsc could drive the same disk (Haiku disabled this path for that reason) | Phase 1 storvsc ignores the IDE class GUID. Later: an opt-in kernel option that makes `bus/ata` skip the disk and has storvsc claim it, with the boot chain vmbus → scsi → hv_storvsc as GRUB boot modules. Never both at once |
| **ACPI (ACPICA from about 2008)** | VMBus on Gen1 does not need ACPI (the guest picks the SINT vector; offers arrive in SIMP). Gen2 needs the ACPI `VMBus` device's `_CRS` for MMIO (synthvid VRAM), and the old ACPICA may not parse newer Hyper-V tables **(unverified)** | Keep the ACPI tie-in out of Gen1 milestones; test the ACPI bus manager on Gen2 early, before M-HV8 |
| **Local APIC dependence** | SINT delivery needs the local APIC; `disable_smp` skips it today | P4; vmbus logs and refuses to start if the APIC cannot be enabled |
| **IRQ code single-CPU assumptions** | `handle_irq` warns on interrupts outside the boot CPU | Target all channels at VP 0; SMP channel spreading is out of scope |
| **RAM cap 1500 MB** | Larger VMs waste memory | Use static memory ≤ 1.5 GB; no balloon |
| **1 kHz PIT tick** | Periodic tick is expensive on Hyper-V | Separate project after this plan: Hyper-V reference TSC page (MSR 0x40000021) + STIMER0. Cheap interim step, as Linux does: when CPUID 0x40000003 grants access to the frequency MSRs, read the TSC rate from `HV_X64_MSR_TSC_FREQUENCY` (0x40000022) instead of calibrating against the PIT |
| **Unhandled offers** | Gen1 also offers VSS, and may offer hv_sock, file copy and other services | Out of scope. vmbus logs and ignores them, and the host then shows those services as not responding. `CheckpointType Disabled` avoids production checkpoints, which need VSS. No PCI passthrough (DDA) or balloon is planned |
| **No public VMBus spec** | Protocol guessing errors | Use OpenVMM (MIT) as the spec and cross-check against two guest implementations |

### Licensing and attribution

- **Licence of the kernel:** most core files are **LGPL-2**: 43 of 48 files in `kernel/kernel/*.c` say "version 2 of the GNU Library General Public License" (e.g. `apic.c`, `irq.c`, `areas.c`). However, `dma.c` is GPL-2, and `kmalloc.c` and `udelay.c` are Linux-derived (Linus Torvalds copyright, no licence text). The linked kernel image is therefore **effectively GPL-2**, as the brief says. Most drivers (`bus/scsi`, `bus/usb`, `bus/acpi`) are GPL-2; `bus/pci/pci.c` carries the LGPL text.
- Imported code is **BSD-2 (OpenBSD, NetBSD) and MIT (Haiku headers, OpenVMM-derived layouts)**. Both can be used in LGPL-2 core files and in GPL-2 driver images. GPL-2-only Linux code would also be licence-compatible with the kernel; it is avoided because it costs more to port, not because of its licence. Kernel prerequisites (P1-P6) are new code under the LGPL-2 of the files they extend.
- **No Linux GPL-2-only code** is copied anywhere. Linux files are read only to clarify protocol behaviour. If that ever changes, the code goes only into separately loaded driver images, after a legal check of whether Syllable's module model keeps them separate (not reviewed).
- Keep every original BSD/MIT copyright and licence header unchanged at the top of each imported file, and add a line below it: `Ported to Syllable from OpenBSD sys/dev/pv/hvs.c rev <hash>, <date>`.
- Vendored originals go under `third_party/hyperv/{openbsd,netbsd}/` pinned to a commit, per the policy; the adapted files live in the driver directories.
- Add `THIRD_PARTY_NOTICES.md` entries (project, files, commit, licence text) and install the notices with the drivers.
- Dependency note (policy §3): "BSD Hyper-V drivers, about 6k lines total, needed for synthetic devices; nothing smaller exists; no runtime dependency outside the kernel."

---

## 7. Effort and placement

LOC = imported lines kept + new glue. One person-week means about 5 focused days by someone who knows the Syllable kernel. The figures are rough.

| Milestone | Imported (adapted) | New code | Person-weeks |
|---|---|---|---|
| M-HV0 prereqs + hypervisor layer | ~300 (OpenBSD core part, NetBSD i386 asm) | ~320 kernel (P1-P5) | 2 |
| M-HV1 VMBus contact + offers | ~800 | ~300 (bus manager glue, hook table, GUID table) | 2 |
| M-HV2 channels/GPADL/rings + heartbeat/shutdown | ~1,200 + ~700 (NetBSD IC) | ~250 | 2-3 |
| M-HV3 storvsc ro → rw | ~800 (OpenBSD `hvs.c`) | ~250 (`SCSI_host_s` glue) | 2-3 |
| M-HV4 netvsc | ~1,600 (OpenBSD `if_hvn.c` protocol part) | ~350 (net glue, replaces ifnet/mbuf) | 3 |
| M-HV5 mouse + keyboard | ~500 (NetBSD `hvkbd.c`) | ~400 mouse + ~60 appserver (P6) + ~150 appserver input driver | 2 |
| M-HV6 synthvid | — | ~500 kernel + ~400 appserver | 3 |
| M-HV7 timesync + KVP | ~300 timesync + ~500 KVP (OpenBSD) | ~200 (KVP plumbing) | 2 |
| **Total Gen1** | **~6.7k** | **~3.2k** | **18-20** |
| M-HV8 Gen2 (loader, ACPI MMIO, GOP) | — | not estimated | separate plan |

**Placement in the roadmap:**
1. Milestone 1, the modern-toolchain rebuild of the original kernel, must be done first. All of this work depends on a working CMake/GCC/clang build and a QEMU baseline.
2. M-HV0 to M-HV2 come next. They are small, and they prove the kernel prerequisites.
3. M-HV3 and M-HV4 (storage and network) can follow directly, or alternate with virtio work, since both serve "VMs well" (policy §8).
4. M-HV5 to M-HV7 follow in any order.
5. M-HV8 (Gen2) goes after a UEFI boot plan exists.

Each milestone's binary sizes and idle CPU in a Hyper-V VM are added to `docs/budgets.md`.

---

## Sources

- FreeBSD: <https://github.com/freebsd/freebsd-src/tree/stable/14/sys/dev/hyperv>; `sys/conf/files.x86`, `files.i386`, `sys/i386/conf/GENERIC` (stable/14); i386 removal commit d7deefe on main; <https://reviews.freebsd.org/D39395>.
- OpenBSD: <https://github.com/openbsd/src/tree/master/sys/dev/pv> (`hyperv.c`, `hypervreg.h`, `hypervvar.h`, `hvs.c`, `if_hvn.c`, `if_hvnreg.h`, `ndis.h`, `hypervic.c`, `hypervicreg.h`); `sys/arch/{i386,amd64}/conf/GENERIC`, `i82489var.h`.
- NetBSD: <https://github.com/NetBSD/src/tree/trunk/sys/dev/hyperv>; `sys/arch/x86/x86/hyperv.c`; `sys/arch/i386/i386/vector.S`; `sys/dev/acpi/vmbus_acpi.c`; `sys/arch/i386/conf/GENERIC`.
- Haiku: <https://github.com/haiku/haiku/tree/master/src/add-ons/kernel/bus_managers/hyperv>, `busses/scsi/hyperv`, `drivers/hyperv/hyperv_ic`, `drivers/input/hyperv/{hid,keyboard}`, `headers/private/hyperv`; Gerrit changes 10333-10566. Trac #16664 could not be read (unverified).
- Linux (reference only): `drivers/hv`, `drivers/scsi/storvsc_drv.c`, `drivers/net/hyperv`, `drivers/input/serio/hyperv-keyboard.c`, `drivers/hid/hid-hyperv.c`, `drivers/gpu/drm/hyperv`, `arch/x86/include/asm/mshyperv.h`.
- Microsoft: OpenVMM <https://github.com/microsoft/openvmm> (MIT); TLFS <https://learn.microsoft.com/en-us/virtualization/hyper-v-on-windows/tlfs/tlfs>; <https://docs.kernel.org/virt/hyperv/vmbus.html>.
- Review additions: Linux `arch/x86/kernel/cpu/mshyperv.c` (`sysvec_hyperv_callback`), `drivers/hv/connection.c` (`vmbus_versions[]`), `include/hyperv/hvgdk_mini.h`, `drivers/gpu/drm/hyperv/hyperv_drm_drv.c`; Microsoft Learn "Should I create a generation 1 or 2 virtual machine" and `Set-VMVideo`; QEMU `hw/hyperv/` (`vmbus-bridge`, `hv-balloon`); FreeBSD `stable/14` `sys/conf/files.i386`.
- Syllable (local, read-only): `kernel/kernel/{cpuid.c, inc/intel.h, irq.c, init.c, syscall.s, apic.c, inc/apic.h, smp.c, areas.c, mman.c, ksyms.c, devices.c, vfs/dev.c, elf.c, timer.c, sema.c}`, `include/kernel/{irq.h, device.h, scsi.h, usb.h, linux_compat.h, net.h, acpi.h}`, `kernel/drivers/{bus/scsi, bus/acpi, disk/usb/usb_disk.c, net/rtl8139, ps2/ps2.c}`, `appserver/appserver/server/{input.cpp, ddriver.h, desktop.cpp, vesadrv.cpp}`.

---

## Review notes (adversarial review, 2026-12-05)

**Checked against source, and confirmed:**
- OpenBSD: i386 not wired up (i386 GENERIC has `pvbus` but no `hyperv`). `hvs.c` is BSD-2 and about 948 lines, offers protocol up to WIN10 0x602, and attaches to both `ide` and `scsi`.
- NetBSD: official i386 vector stub in `i386/vector.S`; VMBus versions stop at WIN8.1.
- FreeBSD: i386 Hyper-V is in `stable/14` `files.i386`, and commit d7deefe79cb5 (2026-12-01) removes i386 on main.
- Haiku: the Hyper-V stack is by John Davis, from 2026.
- Syllable licences: 43 of 48 `kernel/kernel/*.c` files are LGPL-2.
- Syllable code: the local references are right (`request_irq` IRQ limit, the 1500 MB cap at `init.c:839-841`, `virt_to_phys` cast, static `set_interrupt_gate`, vectors 0xf0-0xf2, `handle_irq` non-boot-CPU error, `init_smp`/`setup_local_apic`, `sys_set_real_time` at `timer.c:221`, `rdmsr`/`wrmsr` in `intel.h`).

**Changes made:**
1. **EOI bug fixed.** The plan used AutoEOI and also called `apic_eoi()`, which EOIs twice. Now the stub uses AutoEOI unless CPUID 0x40000004 EAX bit 9 is set, and calls `apic_eoi()` only when AutoEOI is off. This matches Linux and OpenBSD.
2. **VMBus versions.**
   - Dropped WIN7 and WS2008, which need the legacy receive-interrupt-page scan.
   - Explained why 5.x is not offered (connection ID 4, `msg_sint`), and noted that Linux's lowest version is 4.0.
   - Added the monitor pages to INITIATE_CONTACT.
3. **Per-CPU SynIC and VP index.** Messages and channels target the BSP's VP index from `HV_X64_MSR_VP_INDEX`, and only the BSP's SIMP, SIEFP and SINT are programmed.
4. **Licence.** The plan's "kernel is LGPL-2, not GPL" correction was wrong for the linked kernel. `dma.c` is GPL-2, and `kmalloc.c` and `udelay.c` are Linux-derived, so the kernel is effectively GPL-2. Linux code is now described as avoided because it costs more to port, not because of its licence.
5. **QEMU.** QEMU does have VMBus (`vmbus-bridge`, `hv-balloon`), so the VMBus core can be tested there. The `hv-*` features need KVM.
6. **Gen2.** The 64-bit-only claim is now checked against Microsoft Learn. Added that Gen2 has no PIT, PIC, i8042, S3 or PCI, all of which Syllable's timer and IRQ code depend on, and that Secure Boot must be off.
7. **Synthvid VRAM.** The Gen1 BAR0 method comes from the removed `hyperv_fb`. Current `hyperv_drm` allocates from the VMBus ACPI MMIO window on both generations. Added the synthvid versions.
8. **Dates and origins.**
   - `hyperv_fb` was deprecated in 2025-10. Its removal was posted 2025-12-27 and merged for Linux 7.0-rc1.
   - NetBSD's VMBus code is an OpenBSD port, and its `hvkbd.c` comes from FreeBSD `hv_kbd.c`.
   - The set-1 scancodes come from the host protocol, not from the driver.
9. **Gaps filled.**
   - Interrupt path and latency without polling.
   - Timesync handling of SYNC and SAMPLE messages.
   - TSC frequency MSR as a cheap time-source improvement.
   - Unhandled offers (VSS, hv_sock) and checkpoints.
   - The `Set-VMVideo` documentation does not limit the cmdlet to Gen2.

**Still unverified:**
- LOC figures other than `hvs.c`.
- FreeBSD headers in Haiku Hyper-V files outside the bus manager.
- Haiku `isIDE = false`.
- The S3 BAR0 size.
- `Set-VMVideo` behaviour on Gen1.
- Whether the 2008 ACPICA can parse Hyper-V's tables.
- QEMU `hv-*` under WHPX.
- The licence of FreeBSD review D39395.

---

**Scope note:** Microsoft supports Gen2 VMs for 64-bit guests only, and Gen2 has no PIT, 8259, i8042 or S3 device. A 32-bit Syllable is therefore **Gen1-only**. Synthetic keyboard, video and storage become mandatory only after an x86_64 port.

**Testing:** QEMU has `vmbus-bridge` but needs KVM, which is unavailable inside WSL2 on Windows 10. Test the Hyper-V drivers in a Hyper-V Gen1 VM with the kernel log on COM1, as described in section 5.

## Decisions taken (owner, 2026-12-05)

| # | Decision |
|---|---|
| D1 | **(a)** OpenBSD `hyperv.c` core, plus NetBSD's i386 hypercall and vector stub |
| D2 | **(a)** Generic local-APIC vector API (to be reused for MSI/MSI-X later) |
| D3 | **(a)** First pass = VMBus, heartbeat/shutdown/timesync, storvsc, netvsc. The second pass adds the devices decided in D5–D7 |
| D4 | **(a)** NetBSD split integration-service files; KVP deferred |
| D5 | **(b)** Write a new synthetic mouse driver (about 400 lines) from OpenVMM's protocol, with Haiku and FreeBSD headers as reference. Needs absolute pointer support in the appserver |
| D6 | **(b)** Write a new synthetic video driver from OpenVMM's protocol (about 500 lines kernel + 400 appserver) |
| D7 | **(b)** Port NetBSD `hvkbd.c` |
| D8 | **(b)** Identify as FreeBSD for now (as Haiku does); revisit later |

Linux code may be read for understanding but is never copied, because the new mouse and video drivers must stay permissively licensed.
