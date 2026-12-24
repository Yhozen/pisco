---
title: The log says why a shader is missing
---
The page counted the pipelines it could not make ahead for want of a shader, but not why. For the first five shaders its log
now says it: there is no such file, or the request failed, with the browser's message. A shipped list of pipelines that
breaks off no longer takes the page's own list with it.
