# VirtualBox guest support plan

**Status, 2026-12-31.** The current i386 system boots to its desktop on
VirtualBox 7.2.24. For the remaining evaluation limits see
[open items 201–202](open-items.md). Stage 3I retested HD Audio.
The order and design below are proposals. 3D and printing are out of scope.

## 1. Running the existing system

Use the self-booting Limine disk from the Arch Release build. Convert a
copy with `qemu-img convert -f raw -O vdi image/syllable.img guest.vdi`.
Check it before first boot with
`qemu-img compare -f raw -F vdi image/syllable.img guest.vdi`. Attach the
VDI as primary master. The current `syllable.iso` is a root filesystem.
QEMU's `image_test` supplies the kernel and modules separately. VirtualBox
BIOS reported CD boot failure 0004 and `xorriso -report_el_torito plain`
found no boot catalog. It works as a data CD on secondary master.

| Setting | First test |
|---|---|
| Host | Windows, VirtualBox 7.2.24 r175303 headless, Windows hypervisor active (NEM) |
| Machine | Other/Unknown 32-bit, BIOS, PIIX3, ACPI, I/O APIC, 512 MB, two CPUs, UTC RTC, paravirtualization provider None |
| Devices | PIIX4 IDE, PCnet-FAST III (Am79C973) on NAT, PS/2 keyboard and mouse, VBoxVGA with 32 MB, 3D, sound and USB off |
| Diagnostics | COM1 0x3f8 IRQ 4 server pipe for the shell, COM2 0x2f8 IRQ 3 file for the kernel log. Keep the COM1 reader connected until power-off. |

The tests used disposable copies of existing `build-i686` images while
another build was active. SHA-256 prefixes identify the inputs. The first
disk was `462007cccb506383`, later disks `f2be2a64cfe25a41` and the ISO
`37ed8cb98cd9d9cf`. No guest code or boot options were changed.

| Run | Observed |
|---|---|
| Two CPUs, VBoxVGA | Both CPUs started. Login screen and serial shell worked. One COM1 reconnect hung the guest (201). With the reader kept open, DNS worked and the ACPI power button unmounted AFS and powered off. |
| Two CPUs, VBoxVGA, OHCI, Intel HD Audio | The PS/2 keyboard logged the test user into the desktop. The original probe stopped the VM. After the PCI DMA fix both Stage 3I builds enumerated HDA, played at 44.1 kHz and powered off from the guest with the null backend and output enabled. |
| One CPU, VBoxVGA, OHCI/EHCI, ICH AC’97 | Desktop, DHCP and DNS worked. USB root hubs appeared. No audio node. Wrote a marker on AFS, ran `sync` and `poweroff -f` and saw the filesystems unmount. |
| Four CPUs, VBoxSVGA, xHCI, sound off | All four CPUs started. Desktop, xHCI root hub, DHCP and DNS worked. Read back the marker. Mounted `/dev/disk/ata/cdc/raw` read-only as ISO9660, listed its root and unmounted it. The ACPI button shut the guest down. |

Both graphics choices gave a 1024×768 32-bit boot framebuffer. Check
`/var/log/desktop`, `/var/log/messages`, `route -n` and `host example.org`
on repeat runs. NAT supplied 10.0.2.15 and gateway 10.0.2.2. The appserver
detected an IMPS/2 mouse. The existing AC’97 candidates (`audio/i8xx` and
`sound/i810`) are outside the installed driver set.

**Next evaluation.** Repeat with a fixed build and change one device at a
time. Exercise physical mouse input, USB devices, reboot, sustained disk
and network transfers, save/restore, clock drift and the SSE2 image.
Record the execution backend when comparing timings. Keep the Windows
test separate from QEMU CI, following `tools/hyperv-run.ps1`. No VirtualBox
runner has been added.

## 2. Guest drivers

Use the existing PCI, interrupt, DMA, deferred work and semaphore interfaces.
Load on demand. A machine without the device should keep no VirtualBox
service or buffers. Keep the kernel and its modules in C without floating
point, the session client in native C++ and the build in CMake. No new
runtime dependency is proposed.

| Part | Where it fits | First check |
|---|---|---|
| Guest device | One `vboxguest` driver for PCI `80ee:cafe`. Report guest information, negotiate capabilities, acknowledge interrupts, defer work and expose only the operations each client needs. | The host sees the guest and its active facilities. Disable each capability when its client stops. |
| Pointer | Feed absolute positions into `/dev/input/pointer`. Scale 0–65535 to 0–32767. Negotiate full button and wheel state, otherwise combine positions with PS/2 events. Send pointer shapes to the host. | Cross all four edges, drag, scroll, disable integration and log out. One cursor and one event per click. |
| Screen | Keep the software renderer. Use host resize hints and the appserver's `set_screenmode()`. Validate pitch, aperture and size. Restore the boot mode on exit. | Resize to a size outside today's list, switch to full screen and back, restart the server and recover the console. |
| Time and power | Use host UTC on boot and resume, keep monotonic time independent, test the ACPI button separately from Guest Control shutdown and reboot. Schedule heartbeat only if negotiated. | Pause, save and restore. Check wall time, timers, guest status and clean AFS shutdown. Regular drift correction still needs a design consistent with the no-polling rule. |
| Host–Guest Communication Manager (HGCM) | Share the 32-bit connect, call, cancel and disconnect code in the driver. Bound buffers, validate lengths and retain pages until completion or confirmed cancellation. | Exercise simultaneous clients, a killed caller, host refusal and a restored session. Reconnect and invalidate old handles. |

There is a trap in the screen driver. `fb_find_sizes()` in
`system/sys/kernel/drivers/misc/console/console.c` recognises QEMU's
`1234:1111` and reads register 10 as a count of 64 KiB blocks. On VirtualBox
VGA (`80ee:beef`) a word read there can give the monitor count. Probe the
VirtualBox configuration interface for VRAM and check the PCI aperture
before extending the mapping. Evaluate HGSMI display commands and VBVA
changed rectangles separately, measuring the cost to ordinary drawing.
VMSVGA needs a separate check. Our old VMware appserver plugin is absent
from the image.

## 3. Shared folders

A native `kernel/fs/vboxsf` can call the host's `VBoxSharedFolders` service
through HGCM. No network or SMB client is required. The same mounted files
should work in the shell, FileBrowser and applications.

1. Mount one named share read-only. Map the root, enumerate directories,
   assign stable guest inode numbers, read attributes and files and close
   all handles on unmount. Test with networking off.
2. Add create, write, truncate, rename, delete, flush and timestamps.
   Honour host and guest read-only settings. Check case-only renames,
   accented Latin file names, large files, short writes, concurrent host
   edits and a host that denies access. Start with revalidation on access.
   Avoid write-back caching until host changes and save/restore are safe.
3. Offer automatic mounting of explicitly shared folders under a guest
   directory such as `/mnt/shared`. Check names and apply guest ownership
   and permissions. Leave guest symlink creation disabled. Add mount support
   to the admin service (item 187). Wait for mapping changes, which report
   shares being added or removed, not individual file edits. Drain active
   calls before teardown (item 144). On restore, reject stale handles and
   never replay a write to a replacement share.

## 4. Desktop and management

Use a native session client only on VirtualBox. Keep host policy and guest
permissions in force in both directions. Keep privileged operations out of
the clipboard and desktop client.

- **Clipboard.** Publish a complete update once. Today `DR_SET_CLIPBOARD_DATA`
  in `server/server.cpp` posts `os/System/ClipboardHasChanged` for each
  fragment. Stage incomplete writes, identify the clipboard and suppress
  echoes. Test long text, Latin accents, line endings, simultaneous copies,
  logout and all four direction settings. Add images and HTML separately.
- **File transfers.** Clipboard files, drag and drop and the Guest Control
  file manager use different protocols from mounted folders. Integrate the
  first two with the appserver and FileBrowser. Test both directions, name
  collisions, progress, cancellation and removal of partial files.
- **Seamless windows.** Report visible rectangles from the appserver on
  changes to windows, workspaces, menus and the Dock. Test enter and exit,
  overlapping windows and hidden backgrounds. Multiple monitors also need
  a desktop layout, per-screen modes and pointer mapping.
- **Guest properties.** Publish the OS and integration versions, network
  changes and user session state. Support property notifications, guest
  statistics on request and the host resume counter. Ship updates with
  Syllable. Check compatibility when the host changes.
- **Guest Control.** Make authenticated file operations, launching programs
  with redirected input and output, termination and optional credential
  passing separate opt-in work. Test permissions, logout and failed login.
- **Resource control.** Assess memory ballooning with a safe guest reserve
  and CPU hotplug with scheduler and interrupt support. Both need kernel
  work beyond the guest device. Page Fusion is documented for Windows
  guests only.

## 5. Order and cost

These are estimates of new C and C++ including headers. Stop after each
step to build and boot in QEMU and to run the corresponding VirtualBox
checks. Keep Hyper-V and QEMU display and input tests passing.

| Step | Work and exit check | Lines |
|---|---|---:|
| 0 | Run existing images, capture both serial ports and test the desktop. Repeat the failing cases after separate fixes. | 0 OS changes |
| 1 | VMMDev, status, heartbeat, time and integrated pointer | 1,200–2,000 |
| 2 | Single-screen resize and cursor shapes | 800–1,500 |
| 3 | HGCM, cancellation and text clipboard | 1,200–2,000 |
| 4 | Read-only then writable shared folders, then automount | 2,800–5,100 |
| 5 | Properties, statistics, audio and restore tests across all clients | 1,000–2,000 |
| 6 | Seamless mode, rich clipboard, file transfers and drag and drop | 2,500–4,500 |
| 7 | Multiple monitors and measured display improvements | 1,500–3,000 |
| 8 | Guest Control, optional login and resource management | 4,000–7,000 |

Through step 4, allow roughly 125–250 KB on disk and 150–500 KB of
incremental idle RAM excluding the framebuffer. Aim for under 20 ms of
added startup work. None of these costs has been measured. The current
[driver baseline](budgets.csv) is 2,010,028 bytes. Just over 100 KB of
new drivers would cross 5% even if the total image stays well below its
limit. Measure Release sizes, time to desktop, idle memory, wakeups and
application starts against the same setup. Apply the [5% rule](lightweight-policy.md)
to each budget.

## 6. Sources for implementation

- Oracle's [Guest Additions](https://docs.oracle.com/en/virtualization/virtualbox/7.2/user/guestadditions.html), [automated logins](https://docs.oracle.com/en/virtualization/virtualbox/7.2/user/AdvancedTopics.html) and [VBoxManage](https://docs.oracle.com/en/virtualization/virtualbox/7.2/user/vboxmanage.html) describe the host controls and platform limits.
- Oracle's [VMMDev](https://github.com/VirtualBox/virtualbox/blob/main/include/VBox/VMMDev.h), [VBE registers](https://github.com/VirtualBox/virtualbox/blob/main/include/VBox/Graphics/VBoxVideoVBE.h), [VGA implementation](https://github.com/VirtualBox/virtualbox/blob/main/src/VBox/Devices/Graphics/DevVGA.cpp) and [shared folder client](https://github.com/VirtualBox/virtualbox/blob/main/src/VBox/Additions/common/VBoxGuest/lib/VBoxGuestR3LibSharedFolders.cpp) define the requests and host behaviour.
- Linux [vboxguest](https://github.com/torvalds/linux/tree/master/drivers/virt/vboxguest), [vboxvideo](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/vboxvideo) and [vboxsf](https://github.com/torvalds/linux/tree/master/fs/vboxsf) are references for cancellation, mode changes and filesystem semantics. Check the target release and file licences before reusing code. Follow the [import rules](development-practice.md).
