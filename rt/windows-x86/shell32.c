// SPDX-License-Identifier: GPL-2.0-or-later
// shell32 for 32-bit desktop apps: the user's folders, as Windows XP lays them out under the base's
// C:\Documents and Settings\player (the environment's USERPROFILE, kernel32_desktop.c). A folder asked for is
// there when the call returns, as on Windows, where the shell made them with the profile.
#include "../rt.h"
#include "../vfs.h"

// by CSIDL: 0 for one this runtime does not have
static const char *folder(u32 csidl) {
  switch (csidl) {
  case 0x00: case 0x10: return "C:\\Documents and Settings\\player\\Desktop";                            // DESKTOP, DESKTOPDIRECTORY
  case 0x05: return "C:\\Documents and Settings\\player\\My Documents";                                  // PERSONAL
  case 0x1A: return "C:\\Documents and Settings\\player\\Application Data";                              // APPDATA
  case 0x1C: return "C:\\Documents and Settings\\player\\Local Settings\\Application Data";             // LOCAL_APPDATA
  case 0x23: return "C:\\Documents and Settings\\All Users\\Application Data";                           // COMMON_APPDATA
  case 0x28: return "C:\\Documents and Settings\\player";                                                // PROFILE
  case 0x24: return "C:\\WINDOWS";                                                                       // WINDOWS
  case 0x25: return "C:\\WINDOWS\\system32";                                                            // SYSTEM
  case 0x26: return "C:\\Program Files";                                                                 // PROGRAM_FILES
  default: return 0;
  }
}
static const char *folder_made(u32 csidl) {
  const char *f = folder(csidl & 0xFF); if (!f) return 0;
  char p[260];
  for (const char *s = f + 3; (s = strchr(s, '\\')); s++) { snprintf(p, sizeof p, "%.*s", (int)(s - f), f); vfs_mkdir(p); }
  vfs_mkdir(f);
  return f;
}
// (window, CSIDL with flags, token, flags, path[MAX_PATH]): S_OK, or E_INVALIDARG for a folder not known here
IMP(shell32, SHGetFolderPathA) {
  const char *f = folder_made((u32)ARG(1));
  if (!f) { if (ARG(4)) M8(ARG(4)) = 0; RET(0x80070057u); return; }
  strcpy(GSTR(ARG(4)), f); RET(0);
}
// (window, path[MAX_PATH], CSIDL, make it): whether it is known; of no such folder the path is empty
IMP(shell32, SHGetSpecialFolderPathW) {
  const char *f = folder_made((u32)ARG(2)); if (!f || !ARG(1)) { if (ARG(1)) M16(ARG(1)) = 0; RET(0); return; }
  for (size_t i = 0; i <= strlen(f); i++) M16(ARG(1) + 2 * i) = (u8)f[i];
  RET(1);
}
IMP(shell32, SHGetSpecialFolderPathA) {
  const char *f = folder_made((u32)ARG(2)); if (!f || !ARG(1)) { if (ARG(1)) M8(ARG(1)) = 0; RET(0); return; }
  strcpy(GSTR(ARG(1)), f); RET(1);
}
// files dropped on a window: none ever is
IMP(shell32, DragAcceptFiles) {}
IMP(shell32, DragQueryFileW) { RET(0); }
IMP(shell32, DragFinish) {}
IMP(shell32, SHGetFolderPathW) {
  const char *f = folder_made((u32)ARG(1));
  if (!f) { if (ARG(4)) M16(ARG(4)) = 0; RET(0x80070057u); return; }
  for (size_t i = 0; i <= strlen(f); i++) M16(ARG(4) + 2 * i) = (u8)f[i];
  RET(0);
}
