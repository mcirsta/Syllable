# The admin service

Decided by the owner on 2026-12-20; nothing of it is built yet.

## Why

The kernel checks the rights to a file as Linux does (item 167), so much of
what a desktop changes is for the super user alone: the clock and the time
zone, the users and their passwords, the network, mounting disks, and later
installing the system and packages. The settings and the other programs of the
desktop run as the user who logged in. 0.6.7 did not need a way for them to get
those rights: its kernel only answered `access()`, and the user of the desktop
was usually root. Its programs looked at `getuid()` and disabled what root
alone could change.

## What was decided (owner, 2026-12-20)

- **One service, running as root, does these tasks for the programs.** No
  program with a window runs as root. The other ways were a set-user-ID helper
  for each task, which spreads root's code and its checks over many programs,
  and a second Settings started as root, which runs a whole graphical program
  with root's rights.
- **The user types their own password**, and must be in the group `wheel`, as
  on macOS, Ubuntu and Fedora. Nobody has to know root's password for the
  desktop. The user `syllable` of the image is in `wheel`, and so is the first
  user that the installer makes.

## How it works

**Started when it is needed.** `init` makes the socket `/run/admin`, which
everyone may connect to, and listens on it. At the first connection it starts
`/usr/libexec/admind` as root and hands it the socket. The service takes all
connections until it has had none for a minute, and then ends; `init` listens
again. Nothing runs while nobody asks.

**Who asks.** Message ports cannot be used: any program can send to any port,
and a message does not say who sent it (item 167). A local socket does: the
service asks the kernel for the user at the other end (`SO_PEERCRED`).

**The proof.** Before its first task, a connection gives the user's password,
which the service checks against `/etc/shadow`, together with the user's
membership of `wheel`. Root needs no proof. The proof holds for the
connection: a window of the settings keeps one connection while it is open,
so it asks once. A wrong password is answered after a pause of two seconds.

**The tasks.** Each one is a fixed request with arguments that the service
checks: no shell commands, and no paths that the caller chooses where the task
is not about a path. Each task done goes to the system log, with the name of
the user. The first tasks are those of the page Date and Time: the date and
the time, which go to the hardware clock too, and the time zone, a link
`/etc/localtime` to one of `/usr/share/zoneinfo`. Others come with the pages
and programs that need them: users and groups, passwords, the network,
mounting disks, the installer and the packages.

**The requests** are `os::Message`s, flattened as between the programs and the
application server, which already reads what any program sends it. The service
is a small C++ program linked with libsyllable.

**In libsyllable** a class connects to the service and sends the requests,
and one dialog, the same for all programs, asks for the password in the
program's language.

**What the user sees.** A page for the system shows its values to everyone.
Apply asks for the password once for each window. A user who is not in
`wheel` is told that only an administrator may change it.

## Not part of it

Rules for each task in files, as Linux's polkit has; asking from another
machine; another user's password than the user's own. Full support for several
users is a planned feature ([planned-features.md](planned-features.md)).
