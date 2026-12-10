<div align="center">

<img src="assets/umbra-512.png" width="104" alt="Umbra logo">

# Sub Umbra Browser

**A quiet, dark, private browser for Windows.**<br>
One 1.5 MB program on the Chromium engine, with ghost tabs through Tor, a built-in password vault and family controls.

[![Release](https://img.shields.io/github/v/release/YoItSoul/Sub-Umbra-Browser?style=flat-square&color=7c6cf0&label=release)](https://github.com/YoItSoul/Sub-Umbra-Browser/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/YoItSoul/Sub-Umbra-Browser/total?style=flat-square&color=2b2b36)](https://github.com/YoItSoul/Sub-Umbra-Browser/releases)
[![Build](https://img.shields.io/github/actions/workflow/status/YoItSoul/Sub-Umbra-Browser/build.yml?style=flat-square&color=2b2b36&label=build)](https://github.com/YoItSoul/Sub-Umbra-Browser/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/license-GPL--3.0-2b2b36?style=flat-square)](LICENSE)
[![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-2b2b36?style=flat-square)](https://github.com/YoItSoul/Sub-Umbra-Browser/releases/latest)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-support-7c6cf0?style=flat-square&logo=kofi&logoColor=white)](https://ko-fi.com/studioblack)

<a href="https://github.com/YoItSoul/Sub-Umbra-Browser/releases/latest"><img src="https://img.shields.io/badge/Download_Umbra.exe-7c6cf0?style=for-the-badge" alt="Download Umbra.exe" height="34"></a>&nbsp;
<a href="#if-microsoft-defender-flags-umbra"><img src="https://img.shields.io/badge/Defender_flagged_it%3F_Report_it_as_safe-2b2b36?style=for-the-badge" alt="Defender flagged it? Report it as safe" height="34"></a>

<img src="assets/screenshots/home.png" alt="Umbra's start page" width="900">

</div>

*Sub umbra* is Latin for "under the shadow", from Psalm 17:8 in the Vulgate: "sub umbra alarum
tuarum protege me" ("hide me under the shadow of thy wings").

## Highlights

- **Ghost tabs through Tor.** Optional private tabs that leave nothing behind and hide your address.
  Tor is downloaded only if you turn them on, and checked against a fingerprint built into Umbra.
- **Umbra Vault.** A built-in password manager with open-source encryption (Monocypher), never
  Windows' own.
- **Private by default.** Ad and tracker blocking, HTTPS-only mode, encrypted DNS, Global Privacy
  Control and third-party cookies off, while you stay signed in where you choose.
- **Kid mode and family controls,** plus Safety & focus for adults: approved sites, screen time,
  breaks, bedtime and grayscale.
- **Small and hardened.** One file, no installer. Control Flow Guard, hardware shadow stacks and
  Microsoft-signed DLLs only inside Umbra's own process.

<table>
  <tr>
    <td width="50%"><img src="assets/screenshots/ghost.png" alt="A ghost tab through Tor"></td>
    <td width="50%"><img src="assets/screenshots/settings.png" alt="Settings"></td>
  </tr>
  <tr>
    <td align="center"><sub>Ghost tab through Tor</sub></td>
    <td align="center"><sub>Settings, in plain language</sub></td>
  </tr>
</table>

## Install

1. Download `Umbra.exe` from the [latest release](https://github.com/YoItSoul/Sub-Umbra-Browser/releases/latest)
   and run it. There is no installer; your settings live in `%LOCALAPPDATA%\Umbra`.
2. Nothing else to install: Umbra runs on the Chromium engine built into Windows 10 and 11.
3. Umbra isn't code-signed yet, so Windows may say "Windows protected your PC". Choose **More info**,
   then **Run anyway**. Each release lists the file's SHA-256 so you can check your download.

To make it your default browser: Settings, Browsing, **Make default**.

From 0.1.2 on, Umbra updates itself: it downloads signed updates in the background and installs them
when you close it (Settings, About, **Update automatically**, or **Restart to update** right away).

### If Microsoft Defender flags Umbra

<a href="https://www.microsoft.com/wdsi/filesubmission"><img src="https://img.shields.io/badge/Open_Microsoft's_report_form-2b2b36?style=for-the-badge" alt="Open Microsoft's report form" height="30"></a>

New programs without a paid signing certificate are sometimes flagged by Defender's machine-learning
checks (names ending in `!ml`). Reporting it helps everyone who downloads Umbra after you:

- **From Umbra:** Settings, About, **Antivirus flagged Umbra?** opens Microsoft's report form with
  the description, "Incorrectly detected" and the definition version filled in, and a button that
  shows Umbra.exe in Explorer for the upload. Add the detection name from Windows Security,
  Protection history.
- **If Umbra can't run:** go to [microsoft.com/wdsi/filesubmission](https://www.microsoft.com/wdsi/filesubmission),
  sign in, choose Home customer and Microsoft Defender Antivirus, upload `Umbra.exe`, choose
  "Incorrectly detected as malware/malicious", and paste:

  > Sub Umbra Browser (Umbra.exe) by Studio Black: a free, open-source (GPL-3.0) web browser for
  > Windows built on Chromium. Source code and releases:
  > https://github.com/YoItSoul/Sub-Umbra-Browser . Release builds are made from the public source
  > by GitHub Actions. We believe this detection is a false positive and ask that it be reviewed.

## Support

Umbra is free, with no ads and no accounts. If it's useful to you, you can
[support it on Ko-fi](https://ko-fi.com/studioblack). Made by Studio Black.

## Build from source

Requires Visual Studio 2022+ with the C++ desktop workload. The first build downloads the engine's
SDK (1.0.4370.26) from nuget.org into `deps/webview2` and keeps it only if its BLAKE2b-512 matches
the value in `build.bat` (checked by `tools/b2sum.cpp`, Monocypher). GitHub Actions builds every push
and attaches `Umbra.exe` to tagged releases.

```
build.bat          -> bin\Umbra.exe (single file, static CRT, UI embedded)
```

The exe is about 1.5 MB. The UI pages (`ui/`) and the word and ad lists (`data/`) are stored in it
compressed (LZMS, by `tools/pack.cpp`, which checks each round trip and fails the build if one
doesn't match) and unpacked in memory. It is the only file: Tor, for ghost tabs, is downloaded on request
(see Ghost tabs).

Dev loop for the UI without rebuilding: `bin\Umbra.exe --ui-dir <repo>\ui`
(also enables DevTools on the browser chrome).

Outside `--dev` / `--ui-dir`, Umbra ignores the `WEBVIEW2_*` override environment variables
(remote debugging port, alternate runtime folder, etc.) so they cannot silently weaken it.
For automated testing: `set WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=--remote-debugging-port=9333` and launch with `--dev`.

### Releases and automatic updates

GitHub Actions builds `Umbra.exe` for every release from the tagged commit and attaches it, with its
SHA-256 in the release notes. Studio Black then signs that exact file and attaches `umbra-update.txt`.

The release key is Studio Black's own. `obj\umbra-sign.exe keygen "%LOCALAPPDATA%\StudioBlack\umbra-release.key"`
makes it once (Monocypher EdDSA; the secret half is encrypted with the passphrase using Argon2id and
XChaCha20-Poly1305), and its public half goes in `kUpdateKey` in `src/update.inc`. It never goes to
GitHub, so even someone in control of the GitHub account can't push an update to installed copies.
Keep a backup of the key file; without it and its passphrase, no further automatic update can be
published (people would download the next version by hand).

Installed copies fetch `releases/latest/download/umbra-update.txt`: the version, size and BLAKE2b-512
of `Umbra.exe`, signed. Umbra takes only a newer version whose signature checks out and whose download
matches the fingerprint, keeps it in `%LOCALAPPDATA%\Umbra\Update`, checks it again right before
swapping it in when you close Umbra, checks the swapped-in file once more (putting the old one back if
anything is off), and deletes the old version at the next start. Tested with a throwaway key: a valid
update installs on close and on "Restart to update"; an altered exe, an edited update file, an older
version and a staged file changed on disk before closing are all refused. Test copies (`--dev`) never
update from GitHub. If Umbra's folder isn't writable (Program Files), the update waits.

## Privacy features

- What websites see: Umbra on Chromium (`Umbra/0.1.2` in the user agent, "Umbra" and "Chromium" in the
  client hints), set before a tab loads anything. Ghost tabs show plain Chromium, so their visitors
  look like everyone else's.
- HTTPS-only mode with a warning page for sites that have no HTTPS. "Always allow this site" on that
  page remembers a trusted work or home-network site (and its subdomains) in Settings, Connection.
- Encrypted DNS (written to the engine's `dns_over_https` prefs at start-up), which also enables Encrypted Client Hello
- Proxy / VPN tunnel (`--proxy-server`, with WebRTC forced through the proxy)
- Clear site data on close, except for an allowlist of sites to stay signed in on
- Site permissions: Umbra's own prompt for camera, microphone, location, notifications and the
  rest (Allow, Allow this time, Block). Click the padlock in the address bar to change the current
  site's permissions and sound; Settings, Privacy lists every site you've allowed or blocked, and can
  refuse all notification requests.
- Sign-in prompt: after a real (user-initiated) password submit or a return from a sign-in
  provider (Google, Microsoft, Apple, GitHub...), a bar offers to save the password and add the
  site to the allowlist
- Global Privacy Control: `Sec-GPC: 1` on every page and frame load and `navigator.globalPrivacyControl`
  in every frame (the signal California, Colorado and similar state laws treat as "don't sell or share").
  Subresource requests don't carry the header: that would cost a round trip to Umbra per request.
- Third-party cookies blocked (Chromium's `profile.cookie_controls_mode` pref, written before the engine
  starts; the engine has no API for it). Tested: a cross-site frame's `SameSite=None` cookie is refused
  with the setting on and stored with it off. Partitioned (CHIPS) cookies still work, keyed to the site
  you're on, so they can't follow you around. Sites you stay signed in on are exceptions (Chromium's
  `[*.]site,*` cookie exception, written at start-up), so embedded sign-ins and work apps keep working.
  Choosing "Keep me signed in" after a single sign-on (Microsoft, Google, Okta...) also keeps the
  provider's login. A site added while Umbra runs gets its exception at the next start.
- Referrers: the engine's default (`strict-origin-when-cross-origin`) already sends other sites only the
  origin, never the page address. Umbra can't remove it: the engine doesn't expose the referrer among the
  request headers it lets an app edit (tested), and removing it entirely breaks embedded YouTube players.
- USB, serial, HID and Bluetooth APIs are switched off in the engine (`--disable-blink-features`), so
  pages can't even see them, unless Settings, Security allows device access.
- Microsoft SmartScreen is opt-in: it sends the addresses you visit and download from to Microsoft. It's
  also off for Umbra's own views (the toolbar and vault), which have nothing to check.
- Background reporting off: crash uploads (`--disable-breakpad`), Domain Reliability reports to Google
  sites, hyperlink-auditing pings, optimization hints, autofill-server lookups, network time queries,
  cast discovery and the Privacy Sandbox ad APIs (Topics, Protected Audience, Attribution Reporting,
  Shared Storage, Private Aggregation).

### What Umbra contacts by itself

Measured 2026-12-08 by sending a fresh test profile through a logging proxy and leaving it idle on the
new-tab page for three minutes. At start-up only, then nothing:

- `pgl.yoyo.org`: Umbra's weekly ad-list update (fresh profiles fetch it at once).
- `config.edge.skype.com`: the engine's Experimentation and Configuration Service (Microsoft).
  Umbra can't turn it off from inside the app. Windows can, for every app on the account that uses the same engine
  (Teams, Outlook and others too): the documented policy `ExperimentationAndConfigurationServiceControl`
  set to 0, from an administrator prompt:
  `reg add HKCU\Software\Policies\Microsoft\Edge\WebView2 /v ExperimentationAndConfigurationServiceControl /t REG_DWORD /d 0 /f`.
  Microsoft notes this also stops its temporary site-compatibility fixes.

With the vault unlocked, the leak check adds `api.pwnedpasswords.com` (5-character hash prefixes
only) and `haveibeenpwned.com` (the public breach list, once a day).
Turning on ghost tabs downloads Tor once from `dist.torproject.org` (or `archive.torproject.org`).
Automatic updates (Settings, About; on by default) fetch one small signed file from `github.com`
a minute after start and every 6 hours, and `Umbra.exe` from the release when there is a newer version.
Family sync adds `sync-umbra.studioblack.dev` when a family is set up; kid mode adds YouTube's public
channel lookups for channel approvals, and one icon request to each tile's site (from Umbra itself,
not a browser tab; an approved YouTube video's tile picture comes from `i.ytimg.com`).

## History

- Settings, History (Ctrl+H): every page opened in a normal tab, grouped by day and searchable. Click
  to open, Ctrl+click for a new tab. A redirect leaves one entry (where it ended up). Kept in
  `history.json`, up to 5,000 pages.
- "Clear site data on close" also clears the page history when Umbra closes, unless the history is locked.
- Accountability lock: an accountability partner types a code (Argon2id-hashed, like the family code
  but separate). While it's on, clearing history, removing entries, changing the code and turning the
  lock off all need that code, and "Clear browsing data" leaves the history alone. The code unlocks for
  10 minutes; five wrong tries lock it out for 1 minute, then 2, 4, 8 and so on.
- Limits: the lock lives in Umbra's settings on this PC. Anyone who can edit files in
  `%LOCALAPPDATA%\Umbra` can delete or edit `history.json` and `settings.json` by hand.

## Ghost tabs

- New ghost tab: the ghost button next to New tab, or Ctrl+Shift+N. Links and pop-ups opened from a
  ghost tab open as ghost tabs too. A violet tab, toolbar and "Ghost" chip show which tabs they are.
- Ghost tabs use an InPrivate profile: cookies, cache and storage live in memory and are gone when the
  last ghost tab closes. The engine still makes an empty profile folder; Umbra deletes it at the next
  start. Ghost tabs never enter history, the saved session, the reopen-closed-tab list or the list of
  sites to wipe on close. No password-save offers and no automatic fill (the key button still fills on
  request). Time on focus-budget sites counts toward the budget without a site name.
- The history gets one record per ghost session: "Ghost browsing", when it started and ended, never
  what was opened. It's written the moment the first ghost tab opens and updated every minute, so it
  survives a crash or power cut. Ghost records stay when page history is wiped on close or by "Clear
  browsing data"; with the accountability lock on, only the code removes them.
- Ghost tabs are optional, because they need Tor and Umbra doesn't ship it. The first ghost tab shows
  what ghost tabs do and offers "Download Tor" (also in Settings, Privacy, with "Remove Tor"). Umbra
  downloads the Tor Project's Expert Bundle 16.0.4 from dist.torproject.org (archive.torproject.org
  as a fallback), unpacks only `tor.exe` (10 MB) into `TorBin`, and keeps it only if its BLAKE2b-512
  (Monocypher) matches the value built into Umbra, taken from the copy checked against the Tor Browser
  Developers' signing key (`deps\tor\README.txt`). The bundle is deleted either way. The check runs
  again before every start, with the file locked against writes until Tor is running, so a tor.exe
  swapped by another program is refused and deleted. Then the ghost tab opens by itself.
- Every ghost session goes through Tor: it starts `tor.exe` and a second engine whose only way out is
  Tor's SOCKS port, with every name resolved by Tor (`--host-resolver-rules` maps all lookups to "not
  found" locally) and WebRTC limited to the proxy. Ghost tabs wait, showing "Connecting to Tor" and the
  percentage, until Tor is ready. Your internet provider sees only a connection to Tor; sites see a Tor
  exit address. Tested: after the download, check.torproject.org says "Congratulations. This browser
  is configured to use Tor." in the ghost tab. Tor stops when the last ghost tab closes and the
  engine's folder (`GhostTor`) is deleted; Tor keeps only its relay directory cache in `tor\data`.
  tor.exe runs in a job object that ends with Umbra. Never in kid mode or while a locked Safety & focus
  mode is on (Tor would go around its DNS filter).
- Screen-recording software on the PC (accountability apps, for example) still sees what's on screen.

## Performance

- Ad blocking: about 3,600 ad and tracking servers from [Peter Lowe's list](https://pgl.yoyo.org/adservers/)
  (free for personal use; snapshot in `data/adhosts.txt`, refreshed weekly into `adhosts.txt`, skipped
  behind a SOCKS proxy). Page and shared-worker requests are checked against the list in a hash set;
  service workers are left alone, since intercepting them breaks some sites (YouTube). Ads can be
  allowed per site.
- Start-up: about 0.5 s from launch to a drawn new tab, and a new tab is ready at once (measured
  2026-12-09). Until then each listed ad server had its own request filter, and the engine re-checks
  its whole filter list on every addition, so preparing a tab took about 4 seconds and froze the window.
  Page loads measured the same either way (Wikipedia, CNN, The Verge).
- What websites see (user agent and client hints) is read from the engine once per engine version and
  kept in `engine-id.json`, so tabs don't wait for it at start-up.
- The page script that spots sign-in forms only measures fields that could be a sign-in, and only in
  the visible tab; the new tab clock wakes once a minute.
- Background tabs sleep (frozen) after 15 minutes and unload (memory freed, reloaded on click,
  back/forward history lost) after an hour. Tabs playing audio never do.
- Keep-awake sites (padlock panel or Settings, Performance) never sleep, unload or drop to low
  memory, and are loaded at start-up so their calls and notifications work.
- Preconnect: while an address or search is typed, Umbra opens the connection before Enter.
- Site caches are capped (Settings, Performance, default 250 MB): the engine's disk cache by size, and
  sites' offline copies (Cache Storage, which Gmail, YouTube and Office fill to hundreds of MB) are
  cleared at start-up once over the limit. Cookies, site storage and service workers stay, so
  nobody is signed out.
- Dev only: `UMBRA_TEST_NO_AD_FILTERS` skips the ad filters for overhead measurements, and
  `UMBRA_TEST_TRACE` writes start-up milestones (milliseconds since launch) to `trace.txt` in the data folder.

## Security

- Pop-ups opened without a click are blocked (allow per site from the bar).
- Tracking tags (`utm_*`, `fbclid`, `gclid` and others) are removed from addresses before loading.
- WebRTC never reveals the local IP address.
- Risky downloads (programs, scripts, installers) ask before saving.
- Under memory pressure (90%), the least recently used background tab unloads.
- Hardened JavaScript (off by default) turns off the JIT compiler: slower pages, smaller attack surface.
- Umbra's own process (which holds the vault key while it's unlocked) is hardened: Control Flow Guard
  and CET hardware shadow stacks; DLLs load only from System32 or by full path, never from the exe's
  folder, network shares or low-integrity files, and only if Microsoft-signed, so nothing dropped next
  to Umbra or injected by other software runs inside it; legacy injection points (AppInit DLLs,
  global hooks) are off; heap corruption ends the process. Web pages run in the engine's own
  sandboxed processes.
- Looking like what it is to antivirus software: Umbra isn't code-signed (that needs a paid
  certificate), so Microsoft Defender's machine-learning checks judge it by its traits. The exe carries
  full version details (company, description, copyright), a normal debug directory naming only
  `Umbra.pdb` (no local paths), and no keyboard-polling import (Ctrl+click reads the key state with
  `GetKeyState`). Defender flagged test copies run from the Temp folder with a remote debugging port,
  which is what cookie-stealing malware does; the same exe scans clean, and Umbra itself refuses
  that port outside `--dev`. To clear a false positive, submit the exe at
  microsoft.com/wdsi/filesubmission as "Incorrectly detected"; signing is the lasting fix.

## Kid mode

One click turns it on (after a parent sets a family code); only the code turns it off. Umbra
restarts into a separate profile with its own tabs, history, bookmarks and cookies. The kids'
tabs are saved when Umbra leaves kid mode and come back the next time it is turned on; the
parent's tabs work the same way in the other direction. Neither side's tabs use memory while the
other side is in use.

Content filtering, in layers:

- CleanBrowsing Family DNS over HTTPS, with no fallback and no proxy: adult, gore, proxy and
  mixed-content sites do not resolve; Google, Bing and DuckDuckGo SafeSearch is forced.
- A built-in list of adult and shock sites and adult top-level domains, checked on every page,
  frame and request; words in web addresses and searches; optional social-media block.
- SafeSearch parameters on Google, Bing, DuckDuckGo, Brave, Startpage and Yahoo; YouTube
  Restricted Mode (Strict).
- Page checks (adult rating tags, titles) after loading. A page caught this way may have shown
  for a moment, so it is logged as an exposure.
- Downloads are blocked; DevTools are off; the vault is not available.

Blocked pages say why in plain language. The parent, after entering the code, sees the address
and each specific reason (list entry, matched word, DNS) without opening the page, and can allow
the site. Blocked searches and exposures appear as alerts with a badge. The kids can see their
own history but not clear it; the parent can review and clear it.

### Approved sites only

Filters judge whole sites, and plenty of sites that pass a filter still talk about things kids
shouldn't stumble into. "Approved sites only" (on by default, and set by the under 6 and 6 to 12
presets) turns it around: nothing opens unless a parent approved it.

- Starter sites: well-known children's sites (PBS KIDS, Starfall, National Geographic Kids, NASA
  Space Place, Khan Academy, Code.org and others) to tick one by one. Nothing is approved until
  ticked.
- Approvals come in three sizes: a whole site, one YouTube channel, or a single page or video.
  Approving a Wikipedia article or one video doesn't open the rest of the site.
- A YouTube channel approval covers the channel's own videos, checked with YouTube's public
  lookup before a video opens, including when YouTube switches videos without loading a page.
- An approved site still gets the search-word and page checks. A single approved page is trusted
  completely.
- On a blocked page the child can press "Ask a parent". Requests wait in Settings, Kid mode, where
  a parent approves the site, just that page, or the channel, or declines.
- The new-tab page shows the approved sites as tiles, each with the site's own picture (its
  home-screen icon or favicon, fetched once from the site and kept in `tileicons.json`; a colored
  letter if it has none; an approved video shows its own thumbnail), so a child who can't read or
  type yet can still pick a site. A Home button
  next to Reload goes back to them from anywhere. A blocked page offers "Go back", "My sites" and
  the same tiles, so a block is never a dead end. Searching works only through Kiddle, a
  search engine for kids, and only if a parent approved it; its results still open only when
  approved. Google's click-tracking redirect is skipped, so requests name the real site.
- Embedded parts of an approved page (the same site, a YouTube player, "are you human" checks)
  load; anything else embedded does not.
- With "Approved sites only" off, the new-tab page still shows tiles: the always-allowed sites, or
  the starter sites if there are none, and a normal (SafeSearch) search box.

### Locking the screen

"Lock the screen" (on by default) makes kid mode fill the screen: tabs and address bar stay, but
Umbra can't be minimized, moved or closed, other monitors are covered and the pointer stays on
Umbra's screen. If anything comes in front (the Start menu, Alt+Tab, another program), Umbra takes
the screen back within a quarter of a second. Saving, printing and uploading files are off,
because each opens a Windows file dialog that can start programs. The parent's code lifts the
lock for 10 minutes; leaving kid mode ends it.

Windows never lets a program block Ctrl+Alt+Del, and from there Task Manager can close Umbra.
A kids' Windows account closes that gap:

1. In your own (administrator) account, Settings, Kid mode: "Install Umbra for all accounts"
   (copies Umbra to Program Files; asks for your Windows password).
2. In Windows Settings, Accounts, Other users, add a standard local account for your child.
3. Sign in to that account, open Umbra from the Start menu, set the family code, and choose
   "Make this the kids' account" (asks for your Windows password again).

From the next sign-in, Umbra is that account's whole screen: no taskbar, Start menu or File
Explorer, and Task Manager, the registry editor and the command prompt are off by policy. If
Umbra ever stops, it starts again; closing it with the code signs out. Policies are written to
the child's account only, never to the parent's, and Umbra refuses to do this to an
administrator account, so a forgotten code can never lock a parent out: sign in to your own
account and remove the child's account, or release it from inside with the code.

Umbra deliberately doesn't use a keyboard hook to swallow keys: that is how screen-locking
ransomware behaves, and Microsoft Defender quarantined a test build that had one.

Wrong codes lock out for 1 minute, doubling each time (persistent across restarts). The code is
stored as an Argon2id hash.

### Screen time and wellbeing

Defaults follow AAP / WHO guidance, with age presets (under 6, 6 to 12, 13+):

- Daily limit (school days and weekends). Time counts only while Umbra is in front and in use.
- Bedtime: screens off an hour before sleep, on again in the morning.
- Breaks every 20 to 60 minutes (look away, move, go outside: outdoor time protects eyesight). The
  break screen is a ring that empties as the break runs, with few words; the page comes back by
  itself when it ends. A parent can end a break early from the bar with the code.
- When time is up, browsing ends at a natural stopping point (when the video or sound ends, at
  most 10 minutes later), with a calm screen and no countdown. A parent can add 15 minutes or an
  hour from the bar with the code.
- A 10-second "Take a breath" pause before habit-forming sites, with a "Never mind" button.
- Calm YouTube: no autoplay, Shorts open as normal videos, no recommendation feeds or end screens.
- Autoplay off everywhere; unread counts hidden from tab titles.
- Grayscale (evening or always) with an amount slider, from slightly softer colors to fully gray;
  evening dimming and warmer tones, larger text.
- The parent sees a week of usage by day and by site.

### Family sync

A household's computers can be linked, so a parent on one computer sees what was blocked on a
child's computer, and the child's "Ask a parent" requests, as they happen, and answers them from
there. Approvals apply on every computer in the family. There's no account, email or outside
sign-in.

1. On a parent's computer (with a family code set): Settings, Family, Start a family.
2. Add a device: Umbra shows a one-time invite code (16 letters and numbers, good for 15 minutes).
   Choose "a child's device" or "a parent's device".
3. On the other computer: Settings, Family, type the invite code and that computer's family code.
   For a kids' Windows account, do this before making it the kids' account.

A request shows up on the parents' computers in well under a second, with a Windows notification if
Umbra isn't in front. Approving or declining needs the family code. Nothing about the family is
shown in kid mode.

How it's protected:

- Every message is sealed on the device with the family's key (XChaCha20-Poly1305, Monocypher).
  The sync server (`server/relay.js`, at sync-umbra.studioblack.dev) only stores and forwards
  sealed messages: it sees a random family id, message sizes and times, and the connecting
  addresses, never a page, a request or a name. It keeps messages for 30 days.
- Approvals are signed with the parents' key (Ed25519). Children's computers hold only the public
  half, so a child who digs the family key out of their own files can't approve anything (tested
  with forged approvals: random, self-signed and unsigned ones were all ignored). On a parent's
  computer the private half is sealed with the family code (Argon2id) and usable only for the 10
  minutes after the code is entered.
- An invite is sealed under its code; the server gets a hash of it and gives it out once.
- No Windows crypto is involved.

The server is one dependency-free Node file plus an nginx site; see `server/`.

## Safety & focus (for adults)

The same protections, opt-in, in Settings, Safety & focus:

- Safe browsing: the adult-site list, explicit-search blocking, forced SafeSearch, YouTube
  Restricted Mode (Moderate) and CleanBrowsing's adult-content DNS filter. Sites can be allowed.
- Lock with the family code: turning anything off or loosening it (including DNS and proxy)
  needs the code. A commitment for your future self.
- Calm YouTube; a pause before distracting sites, with an optional daily budget after which the
  pause is 30 seconds every time; hidden unread counts; grayscale, partial or full (a slider); evening dimming from a
  wind-down time.

What none of this can do: no filter catches everything, and images are not analyzed ("Approved
sites only" is the answer to both). It protects Umbra only, so other browsers need a kids' Windows
account (above), Microsoft Family Safety, or a filtering DNS on the router. On a shared Windows
account, anyone who can delete Umbra's settings can undo it; a kids' account can't reach them.

## Umbra Vault (password manager)

Opens as a panel over the page area (the lock button in the toolbar). Built only on open-source
code compiled into the exe, with no Windows security components (no DPAPI, CNG, TPM or Hello):

- Crypto: [Monocypher](https://monocypher.org) 4.0.2 (`deps/monocypher`, audited, BSD-2/CC0).
  Argon2id (256 MiB, 4 passes, 4 lanes) on the master password; keyed BLAKE2b for key derivation
  and duplicate detection. Everything is encrypted twice with unrelated ciphers: XChaCha20-Poly1305
  inside, then AES-256-CTR with a keyed BLAKE2b MAC outside (on the processor's AES instructions,
  which run in constant time), so a break in either cipher alone reveals nothing. Everything is
  symmetric with 256-bit keys, so there is no RSA or elliptic-curve step for a quantum computer to break.
- Master-password generator: diceware passphrases (8, 10 or 12 words; 10 words is about 129 bits)
  from the [EFF large wordlist](https://www.eff.org/dice) (CC BY 3.0, `data/wordlist.txt`; Umbra refuses to run if the built-in list isn't exactly 7,772 words), drawn
  with the vault's own random generator.
- Security levels, chosen when the vault is made and changeable later (Security page):
  - **No lock:** opens by itself. It keeps passwords out of plain files, but any program running as
    you can read them, and Umbra says so when it's chosen.
  - **Master password.**
  - **Master password and key file** (recommended): a 32-byte key file you keep on a USB drive. A
    160-bit recovery code plus the password unlocks if the key file is lost, and issues a new key file.

  Vaults made before levels existed are this last level, and get the second cipher layer the first
  time they're unlocked (the old file is kept as `vault.umbra.v1.bak`).
- Each password is encrypted again inside the encrypted vault and decrypted only for the moment it
  is copied, filled or revealed. Keys in memory are XOR-masked and page-locked.
- Duplicate detection (keyed fingerprints), strength rating, rotation reminders and a guided
  change-password flow (opens the site's `/.well-known/change-password` with a fresh unique
  password ready to fill). Sites with several accounts get an account picker.
- Strong passwords on sign-up and change forms (Settings, Passwords, "Suggest strong passwords").
  When a page shows a new-password form, the key bar offers a unique generated password; for a
  saved login it also fills the current one. The password is never longer than the field's
  `maxlength` (8 to 24 characters). Umbra remembers it for that site and saves it by itself when
  the form is submitted: a change updates the login (the old password stays in its history in case
  the site turned the new one down), a sign-up adds a login with the username typed on the form.
  A login whose password is compromised gets a warning bar on its sign-in page ("Change it now")
  and on its change-password form. In ghost tabs only a password Umbra generated is saved.
- Leak check (`src/leaks.inc`; Settings, Passwords, or the vault's Security page; on by default).
  A "Compromised" list, badge and warning card mark a login when:
  - its password is in [Pwned Passwords](https://haveibeenpwned.com/Passwords). Lookup by
    k-anonymity: only the first 5 hex characters of the password's SHA-1 go to
    `api.pwnedpasswords.com/range/`, with `Add-Padding: true` so the answer's size reveals nothing.
    The match is made locally. SHA-1 is used only for this lookup, never for protecting data.
  - its site had a verified breach that exposed passwords (Have I Been Pwned's public breach list,
    downloaded whole once a day so the service never learns which sites are saved) and the password
    may be older than the breach. A password's date counts only if it was changed while in the vault;
    a login's first password, or one replaced by an import, may have been in use for years. "I changed
    it after that" dismisses that breach for that login.
  - any other login uses the same password and is compromised. One leak marks every copy.

  Checked after unlock, whenever a password is added or changed, and again weekly. Results are stored
  inside the encrypted vault. Nothing is checked while it's locked. Tested with a throwaway vault:
  "password" was found 52,373,976 times and its duplicate was marked too. A unique password on
  linkedin.com was flagged by LinkedIn's 2012 breach, and the same password on another site was
  flagged through it. A unique password elsewhere stayed clean.
- Fills only on request, only into the top frame of the same site. Copies are kept out of
  clipboard history and cloud sync, and cleared after 30 s.
- Locks after idle time and when Windows locks, sleeps or disconnects. Optionally (Settings > Passwords)
  the window is hidden from screenshots and screen capture while the panel is open; off by default
  because it also hides the window from Parsec and remote desktop. The panel's page process is
  discarded after every unlock, lock and close.
- File: `%LOCALAPPDATA%\Umbra\vault.umbra`, written atomically with the previous version kept as
  `.bak`. A modified or damaged file is refused, never overwritten.

## Bookmarks and import

- Star in the address bar or Ctrl+D bookmarks a page; right-click a bookmark to rename, move or remove it.
- The bookmarks bar is off by default (Settings, Bookmarks).
- Import bookmarks from Opera (including Speed Dial), Opera GX, Chrome, Edge, Brave or Vivaldi;
  their Bookmarks files are plain JSON. Duplicates are skipped.
- Import passwords from a CSV export (Settings, Passwords, Import, or the vault's Security page).
  Logins already saved are updated, and the CSV is overwritten and deleted after import.

`tools\make-icon.ps1` regenerates `assets\umbra.ico`.

## Everyday use

- Default browser: Settings, Browsing, "Make default". Windows lets no app set itself as the default,
  so Umbra registers as a browser for your account only (HKCU, no admin rights) and opens its page in
  Windows' Default apps, where "Set default" is the one remaining click. The row shows when Umbra is
  the default. Windows opens links with `Umbra.exe --single-argument <link>`: everything after the
  marker is read as one link, so a crafted link can't add switches; file paths with spaces open as
  files. If Umbra moves, the next start points the registration at the new place. Not in kid mode.
- Right-click a tab for New tab to the right, Reload, Duplicate, Mute, Close other tabs, Close tabs
  to the right and Reopen closed tab (Ctrl+Shift+T). Ctrl+click a link opens it in a background tab.
- Too many tabs scroll in the strip (mouse wheel) instead of shrinking to nothing.
- A page zoomed in or out shows its zoom (for example "125%") in the address bar; click it to reset.
- A Downloads button (Ctrl+J) appears once something has been downloaded.
- Escape closes Settings, even while the page has focus.
- Settings that can't be changed right now (for example DNS while the safety lock is on) are shown
  dimmed with the reason, instead of hidden.

## Layout

- `src/main.cpp` - window, tabs, settings, session, shortcuts, engine wiring
- `src/json.h` - tiny JSON parser/serializer
- `src/crypto.h`, `src/vault.h` - vault crypto and file format; `src/vault_host.inc` - vault wiring
- `src/update.inc` - automatic updates (signed, installed on close); `src/version.h` - the version
- `tools/umbra-sign.cpp` - makes the release key and signs updates
- `src/report.inc` - "Antivirus flagged Umbra?": Microsoft's report form, filled where it can be
- `src/defaultbrowser.inc` - registering as a browser and opening Windows' Default apps page
- `ui/shell.html` - tab strip, toolbar, window controls, and Settings: a tab of its own with one
  category at a time and "Find a setting" across all of them (Ctrl+F there). The lock icon in the
  address bar opens the same settings as a side panel, starting with the current site's permissions.
  In kid mode Settings stays a side panel.
- `ui/vault.html` - vault panel
- `ui/newtab.html` - start page
- `data/wordlist.txt`, `data/adhosts.txt` - passphrase words and the built-in ad list
- `tools/pack.cpp` - compresses the pages and lists into the exe at build time
- `tools/b2sum.cpp` - BLAKE2b-512 (Monocypher) check for what the build downloads
- `tools/crypto-test.bat` - known-answer tests for the crypto

UI pages are served out of the exe's resources from `https://umbra.invalid/` (the vault from its
own site, `https://umbra-vault.invalid/`, so it runs in a separate process). Web pages can only send
narrow sign-in signals (HTTPS, top frame, size-capped) and cannot load either.

## Data

`%LOCALAPPDATA%\Umbra\` - `settings.json`, `session.json`, `history.json`, `Profile\` (cookies, cache).
Kid mode: `KidProfile\`, `kidsession.json`, `kidbookmarks.json`, `kidhistory.json`, `kidlog.json`
(alerts), `kidtime.json` (screen time, five weeks), `tileicons.json` (tile pictures). Adults' focus budget: `focustime.json`.
Family sync: `family.json` (family key, sealed parent key, device list, alerts).
`engine-id.json`: what websites are told about the engine (see Performance). `Update\`: a downloaded update
waiting to be installed.

## License

GPL-3.0, with an additional permission to link the engine's SDK; see [`LICENSE`](LICENSE) and
[`NOTICE.md`](NOTICE.md). Copyright (C) 2026 Studio Black.
