---
title: A texture left in a slot no longer costs the frame
---
A Direct3D 11 program may leave a 2D texture in a slot where its next shader declares a cube. Direct3D draws all the
same. WebGPU refused our view of it, and with it every command of that list. Such a slot now reads zeros, or the
texture's cube where it has one, and the log names it once. Found in the London scene of Rise of the Tomb Raider;
a program of our own checks it (`tests/run.sh d3d11views d3d11viewsgfx`).
