---
title: Depth pictures read without a copy
---
pisco copied a depth picture before a shader could read it. Now it does so only where the browser needs it: when the shader
blends neighbouring points or takes more than the depth, or the draw uses the same picture for its own depth.
