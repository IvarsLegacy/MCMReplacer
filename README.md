# MCM Replacer

A fast replacement for SkyUI's Mod Configuration menu for Skyrim SE/AE: every MCM in one Prisma UI or Magelight UI menu,
every setting saved and restored automatically, profiles and a start profile for new games.
No ESP, nothing written into saves, no MCM script replaced.

Nexus description and user documentation: [docs/README.md](docs/README.md).

## Building

Requirements: Visual Studio 2022 (MSVC, C++23), [xmake](https://xmake.io) 3.0+, a checkout of
[CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG) and the Skyrim Papyrus compiler
(Creation Kit) for `papyrus/MCMReplacer.psc`.

```
git clone --recursive https://github.com/alandtse/CommonLibSSE-NG lib/commonlibsse-ng
xmake f -p windows -a x64 -m release
xmake
```

`tools/build.ps1` builds the DLL and the Papyrus script, `tools/package.ps1` makes the release archive,
`tools/install.ps1` copies the files into a Skyrim `Data` folder (paths at the top of the scripts).
`tools/build17.ps1` builds the Skyrim 1.7 beta: the same sources against
[alandtse's CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG) 22.x (`COMMONLIB17_PATH`), in its own
`build17` folder, packed as `dist/*-Skyrim-1.7-beta.zip`.

## Layout

- `src/` SKSE plugin: MCM reading and driving (`mcm.cpp`), UI.* hook (`hook.cpp`), the view on Prisma UI or Magelight UI (`view.cpp`),
  settings and profiles on disk (`store.cpp`), pause menu entry (`journal.cpp`)
- `view/MCMReplacer/index.html` the menu page, `view/MCMReplacer/themes/*.css` the looks
- `papyrus/MCMReplacer.psc` native function declarations
- `src/PrismaUI_API.h` from Prisma UI (API header, provided by its authors for use in other mods)
- `src/MagelightUI_API.h` from Magelight UI by Severause (API header, MIT license)

## License

Copyright (C) 2026 LencevioX. GNU General Public License v3.0 (see [LICENSE](LICENSE)); the DLL is built with
CommonLibSSE-NG (GPL-3.0).
