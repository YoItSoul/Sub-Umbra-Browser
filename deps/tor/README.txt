Tor is not shipped with Umbra. Ghost tabs are optional: when someone turns them on, Umbra downloads
the Tor Project's Tor Expert Bundle 16.0.4 for Windows x86_64 (Tor 0.4.9.18), unpacks only tor.exe
into %LOCALAPPDATA%\Umbra\TorBin, and keeps it only if its BLAKE2b-512 (Monocypher) matches the value
in src/privacy.inc. The check runs again before every start.

Source: https://dist.torproject.org/torbrowser/16.0.4/tor-expert-bundle-windows-x86_64-16.0.4.tar.gz
(fallback: https://archive.torproject.org/tor-package-archive/torbrowser/16.0.4/)

The pinned file was checked on 2026-12-08 against the Tor Browser Developers signing key
EF6E 286D DA85 EA2A 4BA7 DE68 4E2C 6E87 9329 8290 (subkey 022D A248 432D 2A0E 0F54 E65E 316C 1FAC D62D 07D9).

tor.exe
  SHA-256      67a4e82af0ff88e04d0cda06d185ce9f140001f182d485295f6e0442925abf43
  BLAKE2b-512  d1b1d4545f2cf754ee46e4ae7f2eb699d2b88bd4d1652d1f78f142460569a3b5c90e1666af75de98de6cd18c1da63a804f92d39ec5df3a2f67f1212e459a9763

To move to a newer Tor: download the new bundle and its .asc, check the signature with the key above,
then update kTorBundle and kTorBlake2b in src/privacy.inc (obj\b2sum.exe prints the BLAKE2b).
Licenses: LICENSE-*.txt (from the bundle's docs folder).
