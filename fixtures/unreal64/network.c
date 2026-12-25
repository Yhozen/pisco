// SPDX-License-Identifier: GPL-2.0-or-later
// A PC without a network: sockets' events, adapters, the proxy; random numbers and the certificate stores
#include "unreal64.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <winhttp.h>
static DWORD WINAPI later(void *e) { Sleep(20); WSASetEvent(e); return 0; }
void part_network(void) {
  { BYTE a[33] = {0}, b[33] = {0}; LONG r = BCryptGenRandom(0, a, 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG); BCryptGenRandom(0, b, 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG); int some = 0; for (int i = 0; i < 32; i++) some |= a[i];
    line("BCryptGenRandom: 0x%08lX, not zeros %d, not twice the same %d, not past the end %d", r, some != 0, !same(a, b, 32), !a[32]); line("with no algorithm and no flag: 0x%08lX", BCryptGenRandom(0, a, 32, 0)); line("with no buffer: 0x%08lX", BCryptGenRandom(0, 0, 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG)); }
  WSADATA w; line("WSAStartup: %d", WSAStartup(0x202, &w));
  { ULONG n = 0; line("GetAdaptersAddresses: %lu", GetAdaptersAddresses(AF_UNSPEC, 0, 0, 0, &n)); line("without the size: %lu", GetAdaptersAddresses(AF_INET, 0, 0, 0, 0)); }
  WSAEVENT e = WSACreateEvent(), f = WSACreateEvent(); WSAEVENT both[2] = {e, f};
  line("WSACreateEvent: %d", e != WSA_INVALID_EVENT && f != e); line("not set: %lu", WSAWaitForMultipleEvents(1, &e, 0, 0, 0));
  line("WSASetEvent: %d", WSASetEvent(f)); line("the second is set: %lu", WSAWaitForMultipleEvents(2, both, 0, 0, 0)); line("it stays set: %lu, as WaitForSingleObject says: %lu", WSAWaitForMultipleEvents(2, both, 0, 0, 0), WaitForSingleObject(f, 0));
  line("all of them: %lu", WSAWaitForMultipleEvents(2, both, 1, 10, 0)); line("WSAResetEvent: %d", WSAResetEvent(f)); line("not set: %lu", WSAWaitForMultipleEvents(2, both, 0, 0, 0));
  { HANDLE t = CreateThread(0, 0, later, e, 0, 0); line("set by another thread: %lu", WSAWaitForMultipleEvents(2, both, 0, 5000, 0)); WaitForSingleObject(t, INFINITE); CloseHandle(t); WSAResetEvent(e); }
  { SOCKET s = socket(AF_INET, SOCK_DGRAM, 0), t = socket(AF_INET, SOCK_STREAM, 0); WSANETWORKEVENTS n; memset(&n, 1, sizeof n);
    line("WSAEventSelect: %d", WSAEventSelect(s, e, FD_READ | FD_WRITE)); line("a datagram socket can be written: %lu", WSAWaitForMultipleEvents(1, &e, 0, 0, 0)); line("WSAEnumNetworkEvents: %d, 0x%lX, error %d", WSAEnumNetworkEvents(s, e, &n), n.lNetworkEvents, n.iErrorCode[FD_WRITE_BIT]);
    line("then nothing: %lu", WSAWaitForMultipleEvents(1, &e, 0, 0, 0)); WSAEnumNetworkEvents(s, e, &n); line("0x%lX", n.lNetworkEvents);
    char b[16]; int r = recv(s, b, 16, 0); line("the socket does not block now: %d %d", r, r < 0 ? WSAGetLastError() : 0); line("a stream socket: %d", WSAEventSelect(t, f, FD_CONNECT | FD_READ | FD_CLOSE)); line("nothing happened to it: %lu", WSAWaitForMultipleEvents(1, &f, 0, 0, 0));
    line("no more events: %d", WSAEventSelect(s, 0, 0)); r = WSAEventSelect(12345, e, FD_READ); line("no socket: %d %d", r, WSAGetLastError()); closesocket(s); line("closed: %d", closesocket(t)); }
  line("WSACloseEvent: %d %d", WSACloseEvent(e), WSACloseEvent(f)); { DWORD r = WSAWaitForMultipleEvents(1, &e, 0, 0, 0); line("a closed one: %lu, error %d", r, WSAGetLastError()); }
  { struct sockaddr_in a = {AF_INET}; a.sin_port = htons(8080); a.sin_addr.s_addr = htonl(0x7F000001); wchar_t t[20]; line("InetNtopW: %s", narrow(InetNtopW(AF_INET, &a.sin_addr, t, 20))); char h[20] = "", p[8] = ""; int r = getnameinfo((struct sockaddr *)&a, sizeof a, h, 20, p, 8, NI_NUMERICHOST | NI_NUMERICSERV); line("getnameinfo: %d %s %s", r, h, p); }
  { HANDLE h = IcmpCreateFile(); char out[64]; SetLastError(0); DWORD n = IcmpSendEcho(h, 0x0100007F, "x", 1, 0, out, sizeof out, 100), err = GetLastError(); line("IcmpSendEcho: %lu, error %lu", n, err); line("IcmpCloseHandle: %d", IcmpCloseHandle(h)); }
  { WINHTTP_PROXY_INFO p; memset(&p, 1, sizeof p); line("WinHttpGetDefaultProxyConfiguration: %d", WinHttpGetDefaultProxyConfiguration(&p)); line("access %lu, a proxy %d, a bypass %d", p.dwAccessType, p.lpszProxy != 0, p.lpszProxyBypass != 0); }
  { HCERTSTORE s = CertOpenSystemStoreW(0, L"ROOT"); line("CertOpenSystemStoreW: %d", s != 0); SetLastError(0); PCCERT_CONTEXT c = CertEnumCertificatesInStore(s, 0); DWORD err = GetLastError(); line("nothing in it: %d, error 0x%08lX", c == 0, err);
    SetLastError(0); c = CertFindCertificateInStore(s, X509_ASN_ENCODING, 0, CERT_FIND_ANY, 0, 0); err = GetLastError(); line("nothing found: %d, error 0x%08lX", c == 0, err); line("CertFreeCertificateContext of none: %d", CertFreeCertificateContext(0)); line("CertCloseStore: %d", CertCloseStore(s, 0));
    s = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, 0); line("a store in memory: %d", s != 0); CertCloseStore(s, 0); }
  line("WSACleanup: %d", WSACleanup());
}
