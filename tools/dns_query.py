#!/usr/bin/env python3
"""Consulta DNS simples (so biblioteca padrao) para testar o ESP32 ADS Block.

Uso:
    python tools/dns_query.py <servidor> <nome> [tipo] [--count N] [--timeout S]

Exemplos:
    python tools/dns_query.py 192.168.1.83 ads.doubleclick.net
    python tools/dns_query.py 192.168.1.83 github.com AAAA
    python tools/dns_query.py 192.168.1.83 x.criteo.com --count 20

Observacao: alguns antivirus interceptam DNS no PC e respondem sozinhos; confira se o
contador de consultas do painel do ESP32 sobe. Veja docs/solucao-de-problemas.md.
"""
import argparse
import random
import socket
import statistics
import struct
import sys
import time

TYPES = {"A": 1, "NS": 2, "CNAME": 5, "MX": 15, "TXT": 16, "AAAA": 28, "HTTPS": 65}
NAMES = {v: k for k, v in TYPES.items()}
RCODES = ["NOERROR", "FORMERR", "SERVFAIL", "NXDOMAIN", "NOTIMP", "REFUSED"]


def build_query(name: str, qtype: int) -> bytes:
    header = struct.pack(">HHHHHH", random.randrange(65536), 0x0100, 1, 0, 0, 0)
    qname = b"".join(bytes([len(p)]) + p.encode("ascii") for p in name.strip(".").split(".")) + b"\x00"
    return header + qname + struct.pack(">HH", qtype, 1)


def skip_name(data: bytes, i: int) -> int:
    while True:
        n = data[i]
        if n == 0:
            return i + 1
        if n & 0xC0 == 0xC0:
            return i + 2
        i += 1 + n


def parse_answers(data: bytes):
    rcode = data[3] & 0x0F
    qd, an = struct.unpack(">HH", data[4:8])
    i = 12
    for _ in range(qd):
        i = skip_name(data, i) + 4
    answers = []
    for _ in range(an):
        i = skip_name(data, i)
        rtype, _cls, ttl, rdlen = struct.unpack(">HHIH", data[i:i + 10])
        i += 10
        rdata = data[i:i + rdlen]
        i += rdlen
        if rtype == 1 and rdlen == 4:
            value = socket.inet_ntoa(rdata)
        elif rtype == 28 and rdlen == 16:
            value = socket.inet_ntop(socket.AF_INET6, rdata)
        else:
            value = f"({rdlen} bytes)"
        answers.append((NAMES.get(rtype, str(rtype)), ttl, value))
    return rcode, answers


def query(server: str, name: str, qtype: int, timeout: float):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(timeout)
    start = time.perf_counter()
    sock.sendto(build_query(name, qtype), (server, 53))
    try:
        data, _ = sock.recvfrom(4096)
    except socket.timeout:
        return None, None, None
    return (time.perf_counter() - start) * 1000, *parse_answers(data)


def main() -> int:
    ap = argparse.ArgumentParser(description="Consulta DNS para testar o ESP32 ADS Block")
    ap.add_argument("server", help="IP do servidor DNS (o ESP32)")
    ap.add_argument("name", help="dominio a consultar")
    ap.add_argument("type", nargs="?", default="A", help="A (padrao), AAAA, TXT, MX, ...")
    ap.add_argument("--count", type=int, default=1, help="repetir N vezes e mostrar estatistica")
    ap.add_argument("--timeout", type=float, default=3.0, help="tempo limite por consulta (s)")
    args = ap.parse_args()

    qtype = TYPES.get(args.type.upper())
    if qtype is None:
        print(f"tipo desconhecido: {args.type} (use um de {', '.join(TYPES)})", file=sys.stderr)
        return 2

    times, lost, last = [], 0, None
    for _ in range(args.count):
        ms, rcode, answers = query(args.server, args.name, qtype, args.timeout)
        if ms is None:
            lost += 1
            continue
        times.append(ms)
        last = (rcode, answers)

    if last is None:
        print("sem resposta (timeout)")
        return 1

    rcode, answers = last
    print(f"{args.name} {args.type.upper()} -> {RCODES[rcode] if rcode < len(RCODES) else rcode}")
    for rtype, ttl, value in answers:
        print(f"  {rtype:<6} {value}  (TTL {ttl})")
    if not answers:
        print("  (sem registros)")
    ips = [v for t, _, v in answers if t in ("A", "AAAA")]
    if ips and all(v in ("0.0.0.0", "::") for v in ips):
        print("  >> BLOQUEADO (resposta 0.0.0.0 / ::)")

    if args.count > 1:
        times.sort()
        p95 = times[max(0, int(len(times) * 0.95) - 1)]
        print(f"{len(times)}/{args.count} respostas | mediana {statistics.median(times):.0f} ms | "
              f"p95 {p95:.0f} ms | perdas {lost}")
    else:
        print(f"{times[0]:.0f} ms")
    return 0


if __name__ == "__main__":
    sys.exit(main())
