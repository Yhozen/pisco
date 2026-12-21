---
title: "Galaxy for 64-bit programs: an app's saves are kept on this machine"
---
A game built on GOG's Steam wrapper saves through Galaxy's `IStorage`, which GOG documents as working on the local file
system with no client and nobody signed in. The 64-bit base now keeps those files, in the folder the SDK documents
below the user's local application data, so they are there in the next run like the rest of the user's folders. A file
is written whole or not at all, and a name that would leave the folder is refused. Nothing goes to GOG's cloud.
