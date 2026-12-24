---
title: Android, lifts kept across runs (work in progress)
---
ART's threads map memory in another order each run, so a library was at another address each time and every run
lifted everything again. A lifted program now runs wherever its image is mapped, and a lift is kept by the image's
code and constants, not its addresses: a run with the lifts kept lifts nothing and shows the app's login screen
40 s after the start, against 40 to 50 minutes when it lifts them ([docs/android.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/android.md)).

- **`pic_delta`**: the lifter writes each of the image's addresses as moved by the module's delta, which the machine
  sets when it loads a module lifted at another address. The modules are 12 % larger. The key leaves out the ELF
  and program headers, which the machine writes into; a library mapped twice (two linker namespaces) gets a module
  for each copy.
- **IPv6 in the kernel**: Android's Java sockets are IPv6 ones; without it every connection failed.
- **Input**: the runtime reads the input ring's events 96 bytes apart, as the hosts write them; keys and text had
  been misread. Typed into, the app's login request's answer on the machine is the oracle's to the pixel.
- **`SW_NET_SOCKS=<host>:<port>`**: the machine's TCP through a SOCKS5 proxy, for a service that refuses the build
  machine's address. `PISCO_LIFT_LOG` lists the modules a run loads.
