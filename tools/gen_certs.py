#!/usr/bin/env python3
"""Gera src/certs.h com as autoridades certificadoras usadas no download da lista.

Os certificados vêm do pacote certifi (lista de raízes da Mozilla). O ESP32 não guarda o conjunto completo
porque não cabe com folga no firmware; aqui ficam só as raízes dos hospedeiros mais comuns de listas.

Uso:  pip install -U certifi cryptography && python tools/gen_certs.py
"""
import pathlib
import sys

import certifi
from cryptography import x509
from cryptography.hazmat.primitives.serialization import Encoding
from cryptography.x509.oid import NameOID

ROOTS = [
    "ISRG Root X1",  # Let's Encrypt (GitHub, adaway.org)
    "ISRG Root X2",
    "USERTrust RSA Certification Authority",  # Sectigo (jsDelivr)
    "USERTrust ECC Certification Authority",
    "Sectigo Public Server Authentication Root R46",
    "Sectigo Public Server Authentication Root E46",
    "DigiCert Global Root G2",
    "DigiCert Global Root G3",
    "GTS Root R1",  # Google Trust Services (Cloudflare e outros)
    "GTS Root R4",
    "Amazon Root CA 1",
    "GlobalSign Root R46",  # jsDelivr pela Fastly
    "GlobalSign Root E46",
]


def main():
    found = {}
    for cert in x509.load_pem_x509_certificates(pathlib.Path(certifi.where()).read_bytes()):
        cn = cert.subject.get_attributes_for_oid(NameOID.COMMON_NAME)
        if cn and cn[0].value in ROOTS:
            found[cn[0].value] = cert.public_bytes(Encoding.PEM).decode()
    missing = [r for r in ROOTS if r not in found]
    if missing:
        sys.exit("Raízes não encontradas no certifi: " + ", ".join(missing))

    out = [
        "// Gerado por tools/gen_certs.py a partir do certifi (Mozilla). Não edite à mão.",
        "#pragma once",
        "",
        "static const char ROOT_CAS[] =",
    ]
    for name in ROOTS:
        out.append("    // " + name)
        out += ['    "%s\\n"' % line for line in found[name].strip().splitlines()]
    out[-1] += ";"
    path = pathlib.Path(__file__).resolve().parent.parent / "src" / "certs.h"
    path.write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    print("%d certificados em %s" % (len(ROOTS), path))


if __name__ == "__main__":
    main()
