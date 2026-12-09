# Notices

Sub Umbra Browser is free software by Studio Black, licensed under the GNU General Public License,
version 3 (see `LICENSE`).

## Additional permission (GPL-3.0 section 7)

Umbra links Microsoft's WebView2 SDK loader (`WebView2LoaderStatic.lib`), which is not under the GPL.

If you modify this Program, or any covered work, by linking or combining it with the Microsoft
WebView2 SDK (or a modified version of that library), containing parts covered by the terms of the
Microsoft WebView2 SDK license, the licensors of this Program grant you additional permission to
convey the resulting work.

## Third-party components

| Component | License | Where |
| --- | --- | --- |
| [Monocypher](https://monocypher.org) | CC0-1.0 or BSD-2-Clause | `deps/monocypher` |
| [Microsoft WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2) | Microsoft (BSD-3-Clause-style) | downloaded by `build.bat` |
| [EFF large wordlist](https://www.eff.org/dice) (minus its 4 hyphenated words), for vault passphrases | CC BY 3.0 | `data/wordlist.txt` |
| [Peter Lowe's ad and tracking server list](https://pgl.yoyo.org/adservers/) (snapshot 2026-12-07), refreshed weekly | Free for personal use | `data/adhosts.txt` |
| [Tor](https://www.torproject.org) | BSD-3-Clause (with OpenSSL, libevent, zlib) | downloaded by Umbra on request; `deps/tor` |
