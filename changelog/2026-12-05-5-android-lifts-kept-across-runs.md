---
title: Android, lifts kept across runs (work in progress)
---
ART's threads map memory in another order each run, so a library was at another address each time and every run
lifted everything again. A lifted program now runs wherever its image is mapped, and a lift is kept by the image's
code and constants, not its addresses: the next runs load what the first lifted (about 45 minutes on 8 cores)
([docs/android.md](https://github.com/Yhozen/pisco/blob/main/docs/android.md)).

- **`pic_delta`**: the lifter writes each of the image's addresses as moved by the module's delta, which the machine
  sets when it loads a module lifted at another address. The modules are 12 % larger.
- **IPv6 in the kernel**: Android's Java sockets are IPv6 ones; without it every connection failed.
- **Input**: the runtime reads the input ring's events 96 bytes apart, as the hosts write them; keys and text had
  been misread.
- **`SW_NET_SOCKS=<host>:<port>`**: the machine's TCP through a SOCKS5 proxy, for a service that refuses the build
  machine's address. `PISCO_LIFT_LOG` lists the modules a run loads.
