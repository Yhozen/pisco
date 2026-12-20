---
title: A draw says where its constants are
---
A Direct3D 11 game writes the constants of nearly every draw to a new place in memory. The page made a WebGPU object for
each place; now it makes one for all of them and gives the place with the draw. A draw whose constant buffer is too small
is left out alone, where before all the draws sent with it were lost.

In the first hall of BioShock Remastered the frames go from 49 to 70 a second (an M1, Chrome), and a frame is no later on
the screen for it. Direct3D 9, Direct3D 12, OpenGL and Vulkan games draw as before.
