---
title: .NET Framework apps are tested in CI
---

GitHub's runner now installs the .NET 8 SDK, so the test of .NET Framework apps runs there: for a pull request that can
reach them, and after each merge. Until now it was skipped, and a
change that broke such an app was seen only on a machine with the SDK. The SDK and the packages the test is compiled
against are fixed by version and checksum.
