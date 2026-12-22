---
title: "Direct3D 11: a shader with more than 10 storage buffers"
---
Chrome gives a shader stage 10 storage buffers on a Mac; Direct3D 11 gives 128 views. A vertex shader of Rise of the
Tomb Raider that draws hair reads 11, so its pipeline was refused. A shader over the limit now reads structured buffers
that are only read as uniform buffers: a copy of the view, made again when its bytes change. A view of more than 65,536
bytes does not fit; its draws are left out, and the log says its size.
