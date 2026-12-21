---
title: "Galaxy for 64-bit programs: nobody is logged on, and nobody has a name"
---
Past its swap chain, Rise of the Tomb Raider asks GOG's Steam wrapper whether the player is logged on and what they are
called, and the wrapper asks Galaxy's SDK. `IUser::IsLoggedOn` says no. `IFriends::GetPersonaName` and
`GetFriendPersonaName` give an empty name and the SDK's error for a user who is not signed in.
