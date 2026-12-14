# ESP32 ADS Block

<p align="center"><img src="docs/img/esp32-nodemcu.png" alt="ESP32 NodeMCU (DevKit) board used in the project" width="260"></p>
<p align="center"><sub>Board used in this project: ESP32 NodeMCU (DevKit)</sub></p>

> A network-wide ad and tracker blocker running on a ~US$5 **ESP32**.
> It acts as a DNS "sinkhole" (the Pi-hole idea) with a WiFi setup portal, a web dashboard, per-day history and
> blocklist updates done on the chip itself.

🇧🇷 [Versão em português](README.md) (the main documentation in `docs/` is currently **Portuguese only**;
translations are very welcome — see [CONTRIBUTING.md](CONTRIBUTING.md), in Portuguese as well).

---

## Contents

- [What it is](#what-it-is)
- [Features](#features)
- [How it works](#how-it-works)
- [Requirements](#requirements)
- [Quick start](#quick-start)
- [WiFi setup](#wifi-setup)
- [Pointing your router at the ESP32](#pointing-your-router-at-the-esp32)
- [Using the dashboard](#using-the-dashboard)
- [Limitations](#limitations)
- [Security and privacy](#security-and-privacy)
- [Performance](#performance)
- [Repository layout](#repository-layout)
- [License and credits](#license-and-credits)

## What it is

Most ads and trackers are served from well-known domains (e.g. `ads.doubleclick.net`). Before a device loads
anything from one, it asks a DNS server for its IP address. This project puts an ESP32 in the place of that DNS server:

- if the domain is on the blocklist, the ESP32 answers `0.0.0.0` and the ad **never loads**;
- otherwise it asks the real upstream DNS (`1.1.1.1` by default) and relays the answer.

Only tiny **DNS queries** go through the ESP32 — not your video, downloads or pages — so **browsing does not get slower**.

## Features

**Blocking**
- Built-in list of ~90 common ad/tracker domains (works out of the box).
- **DoH mitigation:** blocks the hostnames of major DNS-over-HTTPS providers (`dns.google`, `cloudflare-dns.com`, `dns.quad9.net`…) and answers NXDOMAIN to the Firefox and iCloud Private Relay "canary" names so they turn DoH off on this network (see limitations).
- **Optional dashboard password** (user `admin`), set in the WiFi portal or in the dashboard.
- **Name on the network:** the dashboard also opens at `http://adsblock.local/` (mDNS).
- **Choice of upstream DNS** (Cloudflare, Google or Quad9) with **automatic failover** to the secondary server.
- **Per-hour chart for today**, **pause blocking** for 10/30 min, and optional **weekly automatic list update** (4 am).
- **Optional large list** (default: [StevenBlack/hosts](https://github.com/StevenBlack/hosts), ~80k domains),
  downloaded by the ESP32 itself in ~40 s and stored in flash as sorted 32-bit hashes.
- Blocking a domain also blocks all its subdomains.
- **Allowlist** (always wins) and **custom blocklist**, both editable from the web UI.

**Networking**
- **WiFiManager** captive portal to choose the WiFi network.
- DNS server with a 60 s **cache** and **asynchronous** forwarding (many queries in flight).
- Time via NTP (fixed UTC−3 / Brasília time; change `TZ_SEC` in the source).

**Dashboard (port 80)**
- Summary cards, **per-device** statistics (with names), **latest blocked** domains with a one-click **Allow** button.
- **Per-day history** saved to flash (60 days) with a detail page and **CSV export**.
- Hardware info card (chip, flash, RAM, WiFi, MAC, firmware, temperature, last reset reason).
- Light/dark theme, 2-column responsive layout (phone, tablet, desktop).

## How it works

```
 Phone / PC / TV                    ESP32 ADS Block                     Internet
 ───────────────                    ───────────────                     ────────
 "IP of ads.example.com?" ───────►  on the blocklist?
                                      │ yes ──► answer 0.0.0.0   (ad never loads)
                                      │ no  ──► cached? ── yes ─► answer
                                      │                  └─ no ──► ask 1.1.1.1 ──► answer (cached)
 "IP of google.com?"      ◄──────────┘

 Real traffic (video, pages, downloads) does NOT go through the ESP32.
```

Your router's **DHCP DNS setting** is pointed at the ESP32's IP so every device uses it. Internals are described in
[docs/arquitetura.md](docs/arquitetura.md) (Portuguese).

## Requirements

| Item | Detail |
|---|---|
| Board | Any **ESP32** with **4 MB flash** (tested on an ESP32 DevKit, chip ESP32-D0WD-V3) |
| Cable | USB **data** cable |
| Network | **2.4 GHz** WiFi, and a router that lets you change the DHCP DNS server |
| Software | **Flash only:** [Python 3](https://www.python.org/downloads/) (the installer does the rest). **Build:** [PlatformIO](https://platformio.org/) |

ESP32-S2/S3/C3 are untested. The project targets Arduino-ESP32 2.0.x and the default 4 MB partition table.

## Quick start

### Option A: from the browser (nothing to install)

Open the **[web installer](https://macckk.github.io/ESP_adsBlock/)** in Chrome or Edge on a computer, with the ESP32 on a USB data cable, and click the
install button. The page is in Portuguese. When updating a device already in use, leave **Erase device** unchecked so
WiFi, password, lists and history are kept.

### Option B: Python installer (no build)

Flashes the prebuilt firmware in [`firmware/`](firmware/). Needs only Python 3.

```bash
python install.py          # Windows: you can also double-click install.bat
```

It installs `esptool` if missing, lists serial ports (recognises CP210x, CH340, FTDI), verifies checksums and flashes.
Options: `--port COM6`, `--baud 115200`, `--erase` (wipes all flash incl. WiFi and lists), `--list`.
Re-running it to update **keeps** your WiFi and saved data. The binaries are built from `src/main.cpp` in this repo;
if you'd rather not trust binaries, use option C.

### Option C: build with PlatformIO

```bash
git clone https://github.com/macckk/ESP_adsBlock.git
cd ESP_adsBlock

pio run -t upload          # build and flash (PlatformIO finds the port)
pio device monitor         # optional: serial output at 115200 baud
```

With several serial ports: `pio run -t upload --upload-port COM6` (Windows) or `--upload-port /dev/ttyUSB0` (Linux).
If flashing hangs at `Connecting...`, hold the board's **BOOT** button until it starts writing.

## WiFi setup

1. After flashing, the ESP32 creates an open WiFi network called **`ADS-Block-Setup`**.
2. Connect to it with a phone or PC. The portal opens automatically; otherwise browse to `http://192.168.4.1`.
3. Tap **Configure WiFi**, pick your network, enter the password and save.
4. The ESP32 reboots and connects. Its **IP** is printed on the serial monitor and shown in your router's device list.
5. Open `http://<esp32-ip>/` for the dashboard.

The portal times out after 5 minutes and the board reboots to try again.
**To change network later**, power the ESP32 on **while holding BOOT (GPIO0) for 3 seconds**: this erases the saved
WiFi and reopens the portal. Lists and history are kept.

**Blocklist:** a new device downloads the large list (~88k domains) by itself right after connecting.

## Pointing your router at the ESP32

1. **Reserve the ESP32's IP** in the router's DHCP settings so it never changes.
2. Set the router's **DHCP primary DNS** to the ESP32's IP (leave the secondary empty).
3. Renew DHCP on your devices (toggle WiFi) and watch queries arrive on the dashboard.

Details, an example router, how to undo it and common pitfalls (Chrome "secure DNS", iCloud Private Relay, antivirus):
[docs/roteador.md](docs/roteador.md) (Portuguese).

> ⚠️ If the ESP32 is off, devices using it **cannot resolve names**. Keep it on reliable power and know how to
> revert the router setting.

## Using the dashboard

Open `http://<esp32-ip>/`.

![Dashboard, dark theme](docs/img/painel-escuro.png)

<img src="docs/img/painel-celular.png" alt="Dashboard on a phone" width="320">

(Phone layout shown above. Screenshots use fictitious IPs, names and network; counters and the chart are illustrative.)

Main areas: summary cards, **Clients** (give devices a name), **Latest blocked** (click
**Liberar**/Allow on a domain that broke something), **Daily history** (click a day for details, download CSV),
**Block a domain**, **Allowed domains**, **Large list** (download/update the big blocklist) and **System** (save now,
clear, time, free flash, memory, last reset reason). All HTTP endpoints are in
[docs/interface-web.md](docs/interface-web.md) (Portuguese). The UI text is in Portuguese (without accents).

**When a site or app breaks:** open the dashboard, look at *Últimos bloqueados* (latest blocked) and press
**Liberar** (allow) on the offending domain.

## Limitations

- **DNS only:** can't block ads served from the same domain as the content (e.g. YouTube).
- **Own DNS on devices:** the DoH mitigation (v1.1.0) covers browsers that resolve the provider's name plus Firefox and iCloud Private Relay. It does **not** stop apps using a hard-coded DoH **IP**, VPNs, or hard-coded `8.8.8.8`; only a router firewall can.
- UDP and IPv4 upstream only; no DNS over TCP.
- **Large list limit ≈ 100k domains** (flash space). Entries are 32-bit hashes, so there is a tiny false-positive
  chance (order of 4 in 100,000 lookups); use the allowlist if it happens.
- **Single point of failure** for the devices that use it.
- Firmware uses ~94% of the application partition; new features need optimization or a different partition table.
- Single source file (`src/main.cpp`, ~1500 lines); UI strings are Portuguese-only.

## Security and privacy

- **Optional dashboard password** (user `admin`, 6–32 chars; set in the WiFi portal or the dashboard banner). Without one, anyone on your LAN can change the lists. It uses plain HTTP Basic (no TLS), so it keeps out casual users and cross-site POSTs but not someone sniffing the network; it is stored in clear text in NVS, with a 1-minute lockout after 5 failures. **Forgot it?** Hold **BOOT** for 3 s at power-up (also erases WiFi).
- **Never forward ports 53 or 80 from the internet to the ESP32** (it would be an open DNS resolver).
- The list download over HTTPS **validates the server certificate** against a small set of roots (Let's Encrypt,
  Sectigo, DigiCert, Google, Amazon), which covers GitHub and jsDelivr; other authorities are rejected. `http://` URLs
  are unprotected.
- Upstream forwarding is plain UDP: no DNSSEC/DoT/DoH, sequential transaction IDs.
- **Privacy:** the device stores in its own flash which devices requested which blocked domains (latest 50 and
  each day's top 50, for 60 days). Nothing leaves the device, but the network owner can see every device's blocked
  history. Tell the people using your network.
- Incoming domain names are sanitized (`a-z 0-9 . - _`) before reaching the page or files.

## Performance

Measured on an ESP32-D0WD-V3 at 240 MHz (time spent inside the ESP32):

| Operation | Time |
|---|---|
| Blocked domain | ~3 ms |
| Cache hit | ~2 ms |
| Forwarded to `1.1.1.1` (round trip) | ~30–60 ms |
| Update the 80k-domain list | ~40 s (DNS keeps working) |

RAM: ~21% used by the program; ~180 KB typically free (≈92 KB minimum during a list update).

## Repository layout

```
.
├── README.md / README.en.md      Portuguese / English overview
├── install.py / install.bat / install.sh   Installer: detects the port and flashes the firmware
├── web/                          Browser installer (published on GitHub Pages)
├── firmware/                     Prebuilt binaries + SHA256SUMS
├── platformio.ini                Build configuration
├── src/main.cpp                  The whole firmware
├── src/certs.h                   Root certificates (generated by tools/gen_certs.py)
├── tools/dns_query.py            CLI to test the ESP32's DNS (no dependencies)
├── docs/                         Architecture, web UI/API, router guide, troubleshooting (Portuguese)
├── CONTRIBUTING.md               How to contribute (Portuguese)
└── LICENSE                       MIT
```

## License and credits

Released under the **MIT** license — see [LICENSE](LICENSE).

Built with [Arduino-ESP32](https://github.com/espressif/arduino-esp32) (LGPL-2.1), [PlatformIO](https://platformio.org/),
[WiFiManager](https://github.com/tzapu/WiFiManager) by tzapu (MIT). The default list,
[StevenBlack/hosts](https://github.com/StevenBlack/hosts) (MIT), is **downloaded at runtime and not distributed in
this repository** — respect the license of any list you use. Inspired by [Pi-hole](https://pi-hole.net/).
