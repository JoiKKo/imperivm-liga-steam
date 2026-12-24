# Credits

## Imperivm Liga Steam

**Imperivm Liga Steam** is a modified version of [Imperivm Resurrected](https://github.com/imperivm-resurrected/imperivm-resurrected) with its own improvements to Steam multiplayer. **THIONG** created the original Imperivm Resurrected mod.

The first Liga Steam commit in this repository is dated 21 December 2026. The source files retain their original copyright notices. See the [earlier acknowledgements](https://github.com/JoiKKo/imperivm-liga-steam/blob/v1.0.8/CREDITS.md), the [license](LICENSE) and the [Steamworks exception](ADDITIONAL-PERMISSION.md).

Starting with 1.2.9, **Credits → Source code** opens the GitHub tag for the installed version. **Credits → Licenses** displays the full GNU GPLv3, Steamworks exception and [third-party notices](THIRD-PARTY-NOTICES.md) offline.

## Built on

- **Syncrash** — AlvaroPeyleth (Discord: xtalvarotx), MIT license. https://github.com/AlvaroPeyleth/Imperivm-Syncrash
  The crash protection in `src/hooks/tweaks.cpp` (`InstallCrashFix`) comes from their research: the three sites of the script
  object lists (`0055f500`, `0057177c`, `005717f6`) and the piece that checks `IsKindOf("CVXMapObj")`
  before the virtual call. Here it is applied in memory at startup instead of modifying `gbr.exe`.
  Their analysis of the voices (paths missing from the language packs, including English) was used to check and
  complete the voices fix in `src/mods/vfs.cpp`: it matches 100 % in Spanish and Italian, and English was added.
- **ImperivmVoicesPatch** — Upercat. https://github.com/Upercat/ImperivmVoicesPatch (reference on the voices).
