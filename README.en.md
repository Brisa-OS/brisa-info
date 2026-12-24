[🇧🇷 Português](README.md) · 🇺🇸 English

# Brisa Info

<p align="center"><img src="docs/tela.png" width="80%" alt="Screenshot on the tablet"></p>

**Weather, news, currency rates, radio and podcasts for weak tablets.** A small home server fetches the sources,
merges them, strips the HTML and converts the audio. The tablet receives only a few lines of text (tab-separated,
UTF-8) and plain MP3 that `mpg123` can play.

Part of **[Brisa OS](https://github.com/Brisa-OS/brisa-os)**, a lightweight, touch-first Linux system for old tablets.

```
tablet (C + cairo apps)                 server: brisa-info container (Python standard library + ffmpeg)
  Weather    --- /info/tempo ------->     Open-Meteo (no API key)
  News       --- /info/noticias ---->     RSS/Atom feeds, configurable
  Converter  --- /info/cambio ------>     public exchange-rate APIs, 1 h cache
  Radio      <-- live MP3 96 kbit/s --    Radio Browser + ffmpeg (AAC/HLS/HTTPS → MP3)
  Podcasts   <-- MP3 mono 64 kbit/s --    podcast RSS; the newest episodes are converted ahead of time
```

## Parts

| Folder | Contents |
|---|---|
| `servidor/` | Docker server (Python, no third-party modules, + ffmpeg), installer that creates the token and the firewall |
| `cliente/` | the four tablet apps (Weather, Radio, News, Converter) and the shared `info-cliente.h` |
| `loja/` | Brisa store recipes |

All routes need a token (`X-Info-Token`), which lives only on the server and on the tablet's SD card. The apps keep
the last good answer, so they still show something without network.

## Sources and terms

The server **does not store or redistribute content**: for each request it fetches the source, passes on only what
the tablet needs (headline, short summary, date and link; weather and exchange-rate numbers; audio converted on the
fly) and keeps a short cache. The content belongs to each outlet or service. Brisa Info is meant for **personal
use**: whoever deploys the server is responsible for following each source's terms (rate limits, attribution,
non-commercial use). This repository contains no text, images or logos from the sources.

| Used for | Source | Terms / license |
|---|---|---|
| Weather and city search | [Open-Meteo](https://open-meteo.com/) | [terms](https://open-meteo.com/en/terms) (free API for non-commercial use; data CC BY 4.0, attribution required) |
| Automatic city (by IP) | [ip-api.com](https://ip-api.com/) | [terms](https://ip-api.com/docs/legal) (free for non-commercial use only) |
| Exchange rates | [AwesomeAPI](https://docs.awesomeapi.com.br/) (fallback: [ExchangeRate-API](https://www.exchangerate-api.com/), `open.er-api.com`) | [ExchangeRate-API terms](https://www.exchangerate-api.com/terms) (the open endpoint asks for attribution) |
| Radio stations | [Radio Browser](https://www.radio-browser.info/) | open community directory; the audio streams belong to the stations |
| Podcast search | [iTunes Search API](https://performance-partners.apple.com/search-api) (Apple) | [terms](https://performance-partners.apple.com/search-api) |
| Podcasts (default list: NerdCast, Xadrez Verbal, Mamilos, Durma com essa, O Assunto) | each podcast's public RSS | each producer's |
| News (default list: G1, Folha, BBC News Brasil, Agência Brasil, UOL, CNN Brasil, Estadão, Poder360, DW Brasil, ge, Tecnoblog, Canaltech, Olhar Digital) | each outlet's public RSS feed (list in `servidor/info-servidor.py`, editable in `/dados/feeds.tsv`) | each outlet's; the app shows headline and summary and names the source |

First install: `sudo TABLET_IP=<tablet ip> ADMIN_REDE="<your PC ip>/32" DNS_LAN=<lan dns> bash instala.sh` (later updates: just `sudo bash instala.sh`).

## Hardware

Brisa OS was built and tested on **one specific device**. Other hardware needs adapting (the DTS, U-Boot, drivers
and touch calibration are this tablet's), but the interface, the store and the apps do not depend on it: see
[which tablets are most likely to work](https://github.com/Brisa-OS/brisa-os/blob/main/docs/en/compatibility.md) and
[how to port it](https://github.com/Brisa-OS/brisa-os/blob/main/docs/en/porting.md).

| Item | Part |
|---|---|
| Tablet | **Ainol Novo 7 Rainbow** (7"), generic **SC3076N_V02** mainboard (revision V02, 2012; used by several brands) |
| SoC | **Allwinner A13** (sun5i): single **ARM Cortex-A8** core at 1 GHz, **Mali-400 MP1** GPU (Mesa/lima) |
| PMIC | X-Powers **AXP209** |
| RAM | **512 MB** DDR3 (2× SK Hynix H5TQ2G83EFR, 16-bit bus) |
| Storage | 4 GB **Hynix H27UBG8T2BTR** NAND (MLC, used in SLC mode = ~2 GB) + microSD |
| Display | 7" RGB LCD, **800×480**, LED backlight |
| Touch | capacitive, LT70020A1 sensor with a **Silead GSL1680** controller (I2C) |
| Wi-Fi | **Realtek RTL8188EUS** (USB, 802.11n; swapped in by the author, `rtl8xxxu` driver). Original: MediaTek MT7601U |
| Battery | 3.7 V, 2300 mAh |
| Buttons | Power, Volume −/+, Home (LRADC) |
| Ports | micro-USB OTG (also used in FEL mode for flashing), microSD, DC charger, headphones |

Details, board photos and the reverse-engineering diary (in Portuguese): [`docs/01-hardware.md`](https://github.com/Brisa-OS/brisa-os/blob/main/docs/01-hardware.md).

## Authors

Created together by **Alan Grossi** and **Claude** (Anthropic) in 2026: Alan defines the product, builds and tests
the hardware and approves every release; Claude, through Claude Code, writes the code, the build scripts and the
documentation. Commits carry both names.

## License

GPL-3.0 or later.
