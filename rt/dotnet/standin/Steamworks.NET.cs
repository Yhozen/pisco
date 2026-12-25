// SPDX-License-Identifier: GPL-2.0-or-later
// A stand-in for Steamworks.NET (docs/dotnet.md#steam): the names an app refers to, so that its types load, and one
// answer: Steam is not running. SteamAPI.Init says no, as Valve's does without a Steam client, and an app then takes the
// way it has for that. Nothing here talks to Steam or says that something is owned; whatever else is called fails.
// Built by tools/build-dotnet-standins.sh into bases/dotnet/1/files/dotnet/standin. Declarations follow the interface
// of Steamworks.NET that Hammerwatch 1.41 was compiled against; its own source is not here.
using System;
using System.Reflection;
[assembly: AssemblyVersion("6.0.0.0")]
[assembly: AssemblyTitle("PISCO's stand-in for Steamworks.NET: Steam is not running")]
namespace Steamworks;

public static class SteamAPI { public static bool Init() => false; public static void RunCallbacks() { } public static void Shutdown() { } }
static class Not { public static Exception Running => new InvalidOperationException("Steamworks is not initialized."); }

public enum EResult { k_EResultOK = 1, k_EResultFail = 2 }
public struct CSteamID { public ulong m_SteamID; public CSteamID(ulong id) { m_SteamID = id; } }
public struct PublishedFileId_t { public ulong m_PublishedFileId; }
public struct SteamAPICall_t { public ulong m_SteamAPICall; }
public struct UserStatsReceived_t { public ulong m_nGameID; public EResult m_eResult; public CSteamID m_steamIDUser; }
public struct UserStatsStored_t { public ulong m_nGameID; public EResult m_eResult; }
public struct UserAchievementStored_t { public ulong m_nGameID; public bool m_bGroupAchievement; public string m_rgchAchievementName; public uint m_nCurProgress, m_nMaxProgress; }
public struct GameOverlayActivated_t { public byte m_bActive; }
public struct GameRichPresenceJoinRequested_t { public CSteamID m_steamIDFriend; public string m_rgchConnect; }
public struct P2PSessionRequest_t { public CSteamID m_steamIDRemote; }
public struct P2PSessionConnectFail_t { public CSteamID m_steamIDRemote; public byte m_eP2PSessionError; }
public struct SteamUGCDetails_t { public PublishedFileId_t m_nPublishedFileId; public EResult m_eResult; public string m_pchFileName; public uint m_rtimeCreated, m_rtimeUpdated; }
public struct SteamUGCRequestUGCDetailsResult_t { public SteamUGCDetails_t m_details; public bool m_bCachedData; }

public sealed class Callback<T> { public delegate void DispatchDelegate(T param); public static Callback<T> Create(DispatchDelegate func) => throw Not.Running; }
public sealed class CallResult<T> {
  public delegate void APIDispatchDelegate(T param, bool bIOFailure);
  public static CallResult<T> Create(APIDispatchDelegate func = null) => throw Not.Running;
  public void Set(SteamAPICall_t call, APIDispatchDelegate func = null) => throw Not.Running;
}

public static class SteamFriends {
  public static string GetPersonaName() => throw Not.Running;
  public static bool SetRichPresence(string key, string value) => throw Not.Running;
  public static void ActivateGameOverlayToWebPage(string url) => throw Not.Running;
}
public static class SteamUser { public static CSteamID GetSteamID() => throw Not.Running; }
public static class SteamUtils { public static bool IsOverlayEnabled() => throw Not.Running; }
public static class SteamNetworking { public static bool AcceptP2PSessionWithUser(CSteamID remote) => throw Not.Running; }
public static class SteamUserStats {
  public static bool RequestCurrentStats() => throw Not.Running;
  public static bool StoreStats() => throw Not.Running;
  public static string GetAchievementDisplayAttribute(string name, string key) => throw Not.Running;
  public static bool SetAchievement(string name) => throw Not.Running;
  public static bool GetAchievement(string name, out bool achieved) => throw Not.Running;
  public static bool GetStat(string name, out int data) => throw Not.Running;
  public static bool SetStat(string name, int data) => throw Not.Running;
  public static bool ResetAllStats(bool achievementsToo) => throw Not.Running;
}
public static class SteamUGC {
  public static uint GetNumSubscribedItems() => throw Not.Running;
  public static uint GetSubscribedItems(PublishedFileId_t[] ids, uint max) => throw Not.Running;
  public static bool GetItemInstallInfo(PublishedFileId_t id, out ulong size, out string folder, uint folderSize, out bool legacy) => throw Not.Running;
  public static SteamAPICall_t RequestUGCDetails(PublishedFileId_t id, uint maxAge) => throw Not.Running;
}
