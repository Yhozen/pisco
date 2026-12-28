---
title: A Mac's GPU has less to do for pictures no shader writes into
---
A Mac's GPU can keep the pictures it draws into compressed, unless a shader may write into them too. Games say that of many
pictures and then never do it. Such a picture is made without that permission now, and gets it when a shader first writes
into it. In Gothic 1 Remake's demo the GPU's work on a frame is 1 to 8 % shorter for it.
