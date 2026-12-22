---
title: "Threads that take memory at the same time no longer get the same memory"
---
In a 64-bit app, a big region taken on one thread while another's heap grew could lie on that heap, and both wrote
there. Apps of either width could also stop with "memory access out of bounds" when a thread used memory that another had
just added. All new memory now comes from one place, under one lock, and is added ahead of its use.
