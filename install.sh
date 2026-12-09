#!/usr/bin/env sh
cd "$(dirname "$0")" || exit 1
if command -v python3 >/dev/null 2>&1; then exec python3 install.py "$@"; fi
echo "Python 3 não encontrado. Instale (ex.: sudo apt install python3 python3-pip) e rode de novo." >&2
exit 1
