# Planned features

What is wanted but is not being worked on, with its priority. A gap or a fault
in what exists already is an open item instead ([open-items.md](open-items.md)).

## Low priority

- **Full support for several users** (owner, 2026-12-16). The accounts, the
  login, the home directories and the file permissions are there and stay. What
  is per user already stays so. Until this is done, one user is assumed, and
  what does not keep two users apart is no open item. To be done then:
  - the application server's settings (fonts, colours, mouse, keyboard, screen)
    for each user, instead of one `/etc/appserver.conf` for the machine;
  - managing the accounts in the settings program;
  - changing to another user without ending the session.
