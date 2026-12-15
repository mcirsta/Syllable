# AFS version 2: design

The next version of Syllable's own file system. The owner decided the
direction on 2026-12-15: a newer AFS that borrows from BFS and other file
systems for speed and safety, and that need not be compatible with AFS
version 1 on disk. Not chosen: a port of F2FS, a port of BFS, and code shared
between AFS and BFS.

This is a design, and nothing of it is built. Nothing here is measured
either: no benchmark of version 1 exists yet (step 1 below). What it says of
version 1 was read in `system/sys/kernel/fs/afs`; what it says of BFS, ext4
and F2FS is from memory and was not checked against their sources. Each
choice that was the owner's is marked **Decision** and listed again at the
end; the owner took all five as recommended on 2026-12-15. Open item 163 follows this document.

Version 1 stays as it is for milestone 1, which changes no behaviour.

## What version 1 is

AFS came with AtheOS (Kurt Skauen, 1999 to 2001) and follows the design of
BFS, the file system of BeOS. About 15,400 lines of C.

- **Layout.** A boot block, the superblock at byte 1024, room for a boot
  loader, the block bitmap, the journal, then data. Blocks are in allocation
  groups of at most 65,536 blocks.
- **Addresses.** A run of blocks: group (32 bits), start (16 bits), length
  (16 bits). A run is at most 65,535 blocks.
- **Files.** An inode is one block. It holds 12 runs, one run of blocks that
  hold more runs, and one run of blocks that point to such blocks. Small
  attributes are in the rest of the inode block; so is the file's name.
- **Directories and indexes.** B+trees with nodes of 1024 bytes, whatever the
  block size. Keys are strings or numbers. An index is a tree of the values
  that one attribute has.
- **Journal.** 2048 blocks, for metadata only. A thread writes it out once a
  second.
- **Times.** Created and modified, 64 bits, in microseconds.

What it lacks or does badly, as found in the code:

| | Version 1 | Why it matters |
|---|---|---|
| Checksums | None, on anything. The journal has none either | A damaged block is trusted; a half-written journal is written back |
| Block size | The driver takes others, but `mkfs.afs` and `format` make 1024 only, and nothing else was tried (item 84) | Flash and modern disks work in 4 KiB |
| Large files | A run is at most 65,535 blocks, 64 MiB at 1024 bytes; past the 12 runs, two levels of pointer blocks | Much metadata for a large file |
| On-disk types | The inode holds a pointer of the kernel (`ai_psVNode`); the superblock and the tree nodes hold `int` | The format depends on the compiler; the host tools are 32-bit programs |
| Versions | Three magic numbers, a byte-order field, no feature flags | No way to add to the format and stay mountable |
| Superblock | One copy (an older place, byte 0, is still read) | Its loss is the loss of the volume |
| Journal thread | Wakes every second, with or without work | Against the no-polling rule |
| A journal with entries | Cannot be mounted read-only (item 83) | A volume not unmounted must be written to before it is read |
| Trim | None. No disk driver of ours has it either | Flash slows down as it fills |
| Change time | None (`st_ctime`) | Linux programs expect it |
| Check | On the build host only; repairs the bitmap and the journal (item 84) | Nothing checks a volume in the running system |
| Tree depth | A fixed stack of 100 levels | Harmless; noted |

Not looked at yet: how blocks are chosen for a growing file, whether data is
written before the metadata that points to it, and the largest file there can
be.

## The others, in short

| | AFS 1 | BFS (Haiku) | ext4 | F2FS |
|---|---|---|---|---|
| File blocks | Runs, 16-bit length | Runs, 16-bit length | Extent tree | Block addresses in a node tree |
| Directories | B+tree | B+tree | Hashed tree | Hashed, several levels |
| Attributes with indexes and queries | Yes (queries: not checked) | Yes | No (plain extended attributes) | No |
| Journal | Metadata | Metadata | Metadata, with checksums | None: a log, with checkpoints |
| Checksums of metadata | No | No | Yes | Yes |
| Late allocation | No | No | Yes | Yes |
| Trim | No | Yes | Yes | Yes |
| Feature flags | No | No | Yes, three kinds | Yes |
| Made for flash | No | No | No, but does well | Yes |

F2FS is fast on flash because it writes in a log, in a few streams sorted by
how long the data lives. That is the whole design, not a feature to borrow.
An SSD or NVMe drive does the same inside itself, so on those ext4 is about
as good. The lesson for us is ext4's: extents, late allocation, 4 KiB blocks,
trim, checksums.

## Aims

In this order:

1. **A damaged volume is noticed, not believed.** Checksums, a second
   superblock, a journal that knows where it ends.
2. **A format that can grow** without a version 3.
3. **Less metadata and fewer writes**: 4 KiB blocks, long runs, trim.
4. **No more code than version 1**, or little more. The lightweight policy
   holds; every addition below says what it costs.

Not aims: copy-on-write, snapshots, compression, encryption, several disks,
quotas, names without case, big-endian machines, raw flash.

## The design

### Kept from version 1

Allocation groups with a bitmap. Runs. The inode in one block, with small
attributes and the name inside it. B+tree directories. Attributes, indexes.
A journal for metadata. The B+tree code (`btree.c`, `bt_delete.c`, 3,900
lines) is the best-tested part and is reused, not rewritten.

### 1. Superblock

- A new magic number, `AFS2`, at the same place, so that each driver refuses
  the other's volumes cleanly.
- Feature flags in three sets, as in ext4: *compatible* (an older driver may
  mount), *read-only compatible* (an older driver may mount read-only) and
  *incompatible* (an older driver must refuse).
- A checksum, and a copy at the end of the volume.
- No room for a boot loader: Limine starts from the FAT partition.
- No byte-order field: little-endian only.

Cost: small. This is the part that makes every later change cheap.

### 2. On-disk types

Every structure on disk is made of fixed-width little-endian fields, with no
pointer and no `int`, and its size is checked when the driver is compiled.
The driver keeps its own data beside the inode, not in it. The host tools
can then be ordinary 64-bit programs.

### 3. Blocks of 4 KiB

The default, with 1024 and 2048 still allowed for small volumes. A B+tree
node is one block, not 1024 bytes: fewer levels, one read for each node. An
inode of 4 KiB holds about 3.8 KiB of small attributes, so most attributes
of most files need no block of their own.

Cost: a file under 4 KiB takes 4 KiB. **Decision 1:** 4 KiB by default
(recommended), or keep 1024.

### 4. Checksums

CRC-32C on the superblock, every inode, every B+tree node, every block of
runs, and every transaction in the journal. Not on bitmap blocks at first
(a check can rebuild them) and not on file data.

A block whose checksum is wrong gives an error and a line in the kernel's
log; it is never used. The journal is written back only up to the last
transaction whose checksum is right, which is what makes a power cut in the
middle of a journal write safe.

Cost: one table-driven CRC in the kernel (about 100 lines), four bytes in
each structure, and time for each metadata block read or written. To be
measured.

### 5. Large files

Two ways. **Decision 2.**

- **A. Longer runs** (recommended first). The length of a run becomes 32
  bits where a file's blocks are listed, and the two levels of pointer
  blocks stay. A small change to `stream.c`, and a 4 KiB block of runs
  already holds 340 of them.
- **B. A tree of extents for each file**, as ext4 and XFS have, built on our
  own B+tree with the place in the file as the key. No limit and fast
  seeking in a file of many pieces, but `stream.c` (1,560 lines) is written
  again, and a small file gains nothing.

A is enough unless the measurements show files in many pieces. The feature
flags let B come later.

### 6. Choosing blocks

The way version 1 chooses blocks has to be read first. What is wanted:

- room kept behind a file that is growing, and given back when it is closed
  (BFS does this);
- the inodes of a directory's files near each other;
- runs that start on a 4 KiB border, which 4 KiB blocks give for nothing.

Late allocation, where blocks are chosen only when the data is written out,
is what gives ext4 and XFS their good layouts. It needs a cache of file
pages that can hold data with no place on disk yet, and ours cannot.
**Not in version 2 as planned here**; it is a change to the kernel's cache
first.

### 7. Journal

Still metadata only. Changes:

- A checksum and a sequence number on each transaction (point 4).
- The journal thread sleeps until there is something to write, and then at
  most a second longer: no wake-up on an idle system.
- The drive is told to empty its own write cache when a transaction is
  complete, and again before the journal's space is used anew. Our disk
  drivers have to gain that call; whether they have it was not checked.
- A volume whose journal has entries can be mounted read-only: the entries
  are applied in memory and not written.
- Data before metadata: the blocks of a file are written before the
  transaction that makes them part of the file, so that a power cut does
  not leave a file with another file's old data in it. What version 1 does
  here is not known yet.
- The size of the journal follows the size of the volume, not a fixed 2048
  blocks.

### 8. Trim

Freed blocks are not trimmed one by one: that is slow on many drives.
Instead the driver trims the free space of a group in one go, on request and
when the system is idle (what `fstrim` does on Linux). That needs:

- a trim call in the disk driver interface;
- ATA: the DATA SET MANAGEMENT command;
- an NVMe driver, which we do not have, from OpenBSD (`nvme.c`), by the
  rules for driver imports.

These are work on the block layer, apart from the file system, and they
help version 1 and ext2 as well. **Decision 3:** whether NVMe and trim come
before version 2 (recommended: yes; without them the new format gains
little on flash).

### 9. Inode

- A change time beside the created and modified times. Microseconds stay.
- The checksum.
- Room for more: a size field for the fixed part, so that fields can be
  added under a compatible flag.

### 10. The check

The format is made so that a check can repair it: each inode has its
parent and its name, each structure its checksum, the superblock its copy.
`fsck.afs` learns version 2 on the build host first. A check in the running
system waits for the desktop (tools for the user are graphical), but the
driver itself refuses what is damaged from the first day.

## One driver or two

**Decision 4.**

- **A. A second driver, `fs/afs2`** (recommended), begun as a copy of
  version 1. Version 1 is left alone and stays the driver for old volumes,
  later read-only. Each is loaded only when a volume of its kind is
  mounted, so memory holds one. The price is about 15,000 lines kept twice
  in the tree for as long as version 1 stays.
- **B. One driver for both formats.** Less code in the tree, but every
  access to disk goes through a choice of format, and each change risks
  version 1.

There is no conversion in place. A volume is moved by copying its files,
which the host tools (`afscp`) or the system itself can do. Our images are
built from nothing each time, so only a disk from 0.6.7 would ever need it.

## Steps

Each builds and passes the tests before the next starts.

1. **Measure version 1 and ext2** on our image in QEMU, on a disk image and
   on a real SSD passed through: unpacking a tree of many small files,
   reading it back cold, a large file written and read, a directory of
   10,000 files, removing all of it. The numbers go into `docs/budgets.md`
   and decide points 5 and 6.
2. **Read the rest of version 1**: the choosing of blocks, the order of
   data and metadata, the largest file.
3. **Write the format down**: every structure, field by field, in this
   document's second part.
4. **`mkfs` and `fsck` for version 2 on the build host**, with the driver's
   sources as today (`fs/afs/host`).
5. **The driver**, in this order: superblock and types, 4 KiB nodes,
   checksums, the journal, runs. `power_cut_test` runs from the journal on.
6. **Trim and NVMe**, apart from 2 to 5 and possibly before them.
7. **The root volume moves to version 2** when the tests and a week of use
   say so. Version 1 becomes read-only.

After milestone 1. **Decision 5:** when: straight after milestone 1, or
after the desktop runs (recommended: steps 1 and 2 soon, since they are
cheap and tell us how much there is to gain; the rest after the desktop).

## Decisions

All five decided by the owner, 2026-12-15, as recommended.

| | Question | Decided |
|---|---|---|
| 1 | Default block size | 4 KiB |
| 2 | Large files: longer runs, or a tree of extents | Longer runs; the tree later if the numbers ask for it |
| 3 | NVMe and trim before version 2 | Yes |
| 4 | A second driver, or one for both formats | A second driver, `fs/afs2` |
| 5 | When | Measure and read soon; build after the desktop |
