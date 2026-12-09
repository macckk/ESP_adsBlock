#!/usr/bin/env python3
"""Instalador do ESP32 ADS Block.

Detecta a porta serial do ESP32 e grava o firmware pré-compilado da pasta
`firmware/`. Não precisa do PlatformIO nem de compilador: só de Python 3.8+
(o instalador instala o `esptool` sozinho, se faltar).

Uso:
    python install.py                 # escolhe a porta e grava
    python install.py --port COM6     # porta explícita (Linux: /dev/ttyUSB0)
    python install.py --erase         # apaga TODA a flash antes (zera WiFi e dados)
    python install.py --list          # só lista as portas encontradas
    python install.py --yes           # não pergunta confirmações
"""
import argparse
import hashlib
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
FW = ROOT / "firmware"

# Endereços da tabela de partições padrão de 4 MB (default.csv do Arduino-ESP32).
# O NVS (0x9000, onde fica o WiFi) e o LittleFS (listas, histórico) NÃO são
# tocados por padrão: atualizar o firmware preserva as configurações.
IMAGES = [
    ("0x1000", "bootloader.bin"),
    ("0x8000", "partitions.bin"),
    ("0xe000", "boot_app0.bin"),
    ("0x10000", "firmware.bin"),
]

# Chips USB-serial comuns em placas ESP32 (VID:PID) -> usados só para ordenar.
KNOWN_VIDS = {0x10C4: "CP210x", 0x1A86: "CH340/CH9102", 0x0403: "FTDI", 0x303A: "Espressif USB"}


def ensure_modules():
    """Garante pyserial e esptool; instala via pip se necessário."""
    missing = []
    try:
        import serial.tools.list_ports  # noqa: F401
    except ImportError:
        missing.append("pyserial")
    try:
        import esptool  # noqa: F401
    except ImportError:
        missing.append("esptool")
    if not missing:
        return
    print("Instalando dependências Python:", ", ".join(missing))
    if os.environ.get("ADSBLOCK_REEXEC"):
        sys.exit("Não consegui carregar %s mesmo após instalar. Rode: pip install %s"
                 % (", ".join(missing), " ".join(missing)))
    cmd = [sys.executable, "-m", "pip", "install", "--user", "--quiet",
           "--disable-pip-version-check", "--no-warn-script-location", *missing]
    if subprocess.call(cmd) != 0:
        sys.exit("Falha ao instalar %s. Rode manualmente: pip install %s"
                 % (", ".join(missing), " ".join(missing)))
    # reinicia o script para o Python enxergar os módulos recém-instalados
    os.environ["ADSBLOCK_REEXEC"] = "1"
    sys.exit(subprocess.call([sys.executable, str(Path(__file__).resolve()), *sys.argv[1:]]))


def verify_files():
    """Confere a presença e o SHA-256 dos binários."""
    sums = {}
    sf = FW / "SHA256SUMS"
    if sf.exists():
        for line in sf.read_text().splitlines():
            parts = line.split()
            if len(parts) == 2:
                sums[parts[1].lstrip("*")] = parts[0].lower()
    for _, name in IMAGES:
        p = FW / name
        if not p.exists():
            sys.exit("Arquivo ausente: %s (baixe o repositório completo)" % p)
        want = sums.get(name)
        if want and hashlib.sha256(p.read_bytes()).hexdigest() != want:
            sys.exit("Checksum diferente em %s: arquivo corrompido ou alterado." % name)


def find_ports():
    from serial.tools.list_ports import comports
    ports = list(comports())
    # placas com chip USB-serial conhecido primeiro
    ports.sort(key=lambda p: (p.vid not in KNOWN_VIDS, p.device))
    return ports


def describe(p):
    chip = KNOWN_VIDS.get(p.vid)
    extra = " [%s]" % chip if chip else ""
    return "%s - %s%s" % (p.device, p.description or "porta serial", extra)


def choose_port(args):
    if args.port:
        return args.port
    ports = find_ports()
    if not ports:
        sys.exit("Nenhuma porta serial encontrada.\n"
                 "- Conecte o ESP32 com um cabo USB DE DADOS (alguns cabos só carregam).\n"
                 "- Instale o driver do chip USB (CP210x ou CH340) se o Windows não reconhecer.\n"
                 "- No Linux, adicione seu usuário ao grupo 'dialout' e reconecte.")
    if len(ports) == 1:
        print("Porta encontrada:", describe(ports[0]))
        return ports[0].device
    print("Portas encontradas:")
    for i, p in enumerate(ports, 1):
        print("  %d) %s" % (i, describe(p)))
    while True:
        s = input("Escolha o número da porta do ESP32 [1]: ").strip() or "1"
        if s.isdigit() and 1 <= int(s) <= len(ports):
            return ports[int(s) - 1].device
        print("Opção inválida.")


def esptool(*a):
    return subprocess.call([sys.executable, "-m", "esptool", *a])


def main():
    ap = argparse.ArgumentParser(description="Grava o firmware ESP32 ADS Block")
    ap.add_argument("--port", help="porta serial (ex.: COM6 ou /dev/ttyUSB0)")
    ap.add_argument("--baud", default="460800", help="velocidade da gravação (padrão 460800; use 115200 se falhar)")
    ap.add_argument("--erase", action="store_true", help="apaga toda a flash antes de gravar")
    ap.add_argument("--list", action="store_true", help="apenas lista as portas")
    ap.add_argument("--yes", "-y", action="store_true", help="não pede confirmação")
    args = ap.parse_args()

    ensure_modules()

    if args.list:
        for p in find_ports():
            print(describe(p))
        return

    verify_files()
    port = choose_port(args)

    if args.erase and not args.yes:
        if input("--erase apaga TUDO (WiFi, listas, histórico). Continuar? [s/N] ").lower() not in ("s", "y"):
            sys.exit("Cancelado.")

    print("\nConferindo o chip em %s ..." % port)
    if esptool("--port", port, "chip_id") != 0:
        sys.exit("\nNão consegui falar com o ESP32. Dicas:\n"
                 "- Segure o botão BOOT enquanto aparece 'Connecting...' e solte depois.\n"
                 "- Troque o cabo/porta USB; feche monitores seriais abertos (Arduino IDE, PlatformIO).\n"
                 "- Tente --baud 115200.")

    if args.erase:
        print("\nApagando a flash ...")
        if esptool("--port", port, "erase_flash") != 0:
            sys.exit("Falha ao apagar a flash.")

    print("\nGravando firmware ...")
    cmd = ["--port", port, "--baud", args.baud, "--before", "default_reset", "--after", "hard_reset",
           "write_flash", "--flash_mode", "dio", "--flash_freq", "40m", "--flash_size", "4MB"]
    for off, name in IMAGES:
        cmd += [off, str(FW / name)]
    if esptool(*cmd) != 0:
        sys.exit("\nA gravação falhou. Tente --baud 115200 ou segure BOOT durante o 'Connecting...'.")

    print("""
Pronto! O ESP32 reiniciou.

Próximos passos:
 1. No celular/PC, conecte à rede WiFi "ADS-Block-Setup".
 2. O portal abre sozinho (ou acesse 192.168.4.1) -> escolha sua rede WiFi e a senha.
 3. Descubra o IP do ESP32 no seu roteador, abra no navegador e use-o como DNS
    (veja docs/roteador.md).""")


if __name__ == "__main__":
    main()
