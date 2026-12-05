# SPDX-License-Identifier: GPL-2.0-or-later
"""A stand-in for netd's DNS proxy: dnsproxyd.py SOCKET_PATH [LOG]

bionic's getaddrinfo() asks netd over the unix socket /dev/socket/dnsproxyd. This answers that text protocol (what
bionic's android_getaddrinfo_proxy writes and reads) with the host's own resolver. Run it as root on the host, with
the socket inside the image's root, e.g. ROOT/dev/socket/dnsproxyd.

  request:  "getaddrinfo HOST SERV FLAGS FAMILY SOCKTYPE PROTOCOL NETID" and a NUL byte ("^" for a null string)
  answer:   "222\\0", then per address BE32 1, flags, family, socktype, protocol, addrlen, the sockaddr as the guest
            lays it out (little-endian family), BE32 canonname length (+ bytes, NUL included); then BE32 0
  failure:  "401\\0" and BE32 of the EAI error
Other commands (gethostbyname, gethostbyaddr, resnsend) get the failure answer.
"""
import os
import socket
import struct
import sys
import threading

AF_INET, AF_INET6 = 2, 10  # the guest's (Linux) numbers
EAI_NODATA = 7


def be32(v):
    return struct.pack(">i", v)


def sockaddr(family, addr):
    if family == socket.AF_INET:
        ip, port = addr[0], addr[1]
        return struct.pack("<H", AF_INET) + struct.pack(">H", port) + socket.inet_pton(socket.AF_INET, ip) + bytes(8)
    ip, port, flow, scope = addr
    return (struct.pack("<H", AF_INET6) + struct.pack(">H", port) + struct.pack(">I", flow)
            + socket.inet_pton(socket.AF_INET6, ip.split("%")[0]) + struct.pack("<I", scope))


def answer(line, log):
    w = line.split()
    if not w or w[0] != "getaddrinfo" or len(w) < 7:
        log.write("dnsproxyd: not handled: %s\n" % line)
        return b"401\0" + be32(EAI_NODATA)
    host = None if w[1] == "^" else w[1]
    serv = None if w[2] == "^" else w[2]
    flags, family, socktype, proto = (int(x) for x in w[3:7])
    fam = {0: socket.AF_UNSPEC, AF_INET: socket.AF_INET, AF_INET6: socket.AF_INET6}.get(max(family, 0), socket.AF_UNSPEC)
    try:
        res = socket.getaddrinfo(host, serv, fam, max(socktype, 0), max(proto, 0), 0)
    except socket.gaierror as e:
        log.write("dnsproxyd: %s: %s\n" % (host, e))
        return b"401\0" + be32(EAI_NODATA)
    out = [b"222\0"]
    for f, st, pr, canon, addr in res:
        sa = sockaddr(f, addr)
        out += [be32(1), be32(0), be32(AF_INET if f == socket.AF_INET else AF_INET6), be32(int(st)), be32(pr),
                be32(len(sa)), sa]
        out.append(be32(0))
    out.append(be32(0))
    log.write("dnsproxyd: %s -> %s\n" % (host, ", ".join(sorted({a[4][0] for a in res}))))
    return b"".join(out)


def serve(conn, log):
    with conn:
        buf = b""
        while b"\0" not in buf:
            d = conn.recv(4096)
            if not d:
                return
            buf += d
        conn.sendall(answer(buf.split(b"\0", 1)[0].decode(errors="replace"), log))


def main():
    path = sys.argv[1]
    log = open(sys.argv[2], "a", buffering=1) if len(sys.argv) > 2 else sys.stderr
    try:
        os.unlink(path)
    except FileNotFoundError:
        pass
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.bind(path)
    os.chmod(path, 0o666)
    s.listen(16)
    while True:
        c, _ = s.accept()
        threading.Thread(target=serve, args=(c, log), daemon=True).start()


if __name__ == "__main__":
    main()
