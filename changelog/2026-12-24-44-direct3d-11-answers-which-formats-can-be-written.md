---
title: Direct3D 11 answers what a format can be used for by CheckFeatureSupport
---
`CheckFeatureSupport` took the question's number 2 for another one: an app that asked what a format supports had its
format overwritten and got no answer. FORMAT_SUPPORT now says what `CheckFormatSupport` says. FORMAT_SUPPORT2 says that
a writable view of a colour format can be written, and that R32_FLOAT, R32_UINT and R32_SINT can also be read there and
have atomics, which every WebGPU device can do. Checked by `fixtures/d3d11-formats`.
