# {{NAME}} {{VERSION}}

A fast replacement for SkyUI's Mod Configuration menu. It shows every SkyUI MCM in one quick menu,
saves every setting you change and restores it after loading a save or in a new game.

## Features

- **Every MCM in one menu.** Mod list with search, pages, all option types (toggles, sliders, menus,
  text input, colors, key maps), mod messages and questions. MCM Helper mods work too.
- **No 128 menu limit.** Mods are found directly, without SkyUI's registration, so menus hidden by the
  limit show up as well.
- **Fast.** Drawn with Prisma UI or Magelight UI, whichever you use; most mod pages open in well under a second (a slow mod script stays slow).
- **Settings are saved automatically.** Every change is written to disk at once and restored in the
  background after loading a save or starting a new game. Untick "Restore on load" on a mod's page to
  leave that mod out.
- **Profiles.** Save the settings of all mods into a profile, load it later or in another playthrough,
  or use it as start profile for every new game (it loads in the background after character creation, without
  opening the menu). Missing mods or options are listed, never fatal. In new games the menu remembers how each mod
  looks right after character creation and only opens mods whose saved values differ, so loading gets much faster
  from the second new game on.
- **Start buttons.** Some mods only run after you press their start button once. In a new game the
  menu can find these buttons and press them for you (setting: Off / Ask / Auto). "Never ask" leaves a mod alone
  for good, for mods you only want to start yourself.
- **Looks.** Six looks to pick from under Profiles & Saving: Default, Nordic (close to Skyrim's own menus),
  Parchment, Frost, Ebony and Dwemer. You can add your own, see "Make your own look" below.
- **Controller and keyboard.** D-pad/stick, A select, B back, X default, Y profiles, LB/RB pages.
- **Safe.** No plugin (ESP), nothing is written into your saves, no MCM script is replaced. If a mod's
  page hangs, only that mod is skipped.

## Requirements

- Skyrim Special Edition 1.5.97 or Anniversary Edition 1.6.x (not VR). For Skyrim 1.7.x there is a separate
  **untested beta** file (needs SKSE 2.3.1 and Address Library v13 for 1.7.104).
- [SKSE64](https://skse.silverlock.org/)
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- [SkyUI](https://www.nexusmods.com/skyrimspecialedition/mods/12604)
- [Prisma UI](https://www.nexusmods.com/skyrimspecialedition/mods/148718) **or** Magelight UI (one of the two is enough)
- Optional: [Mod Atlas](https://www.nexusmods.com/skyrimspecialedition/mods/198485) shows an in-game guide to this menu

## Use

- Pause menu > **Mod Configuration** opens this menu.
- Hold **Shift** while choosing Mod Configuration to open SkyUI's original menu instead.
- **Profiles & Saving** (top of the mod list): profiles, start profile, start buttons, "Restore now".
- On a mod's page: "Restore on load", "Forget saved", "Pin to top", "Rename", "Hide from list".
- Uninstalled a mod? Its saved settings are listed under Profiles & Saving > Removed mods, with "Forget".
- **Your own list:** "Pin to top" puts a mod at the top of the list; ▲/▼ change the order of the pinned mods.
  "Rename" gives a mod your own name in the list (empty = its own name again); search finds both names.
  Saved in `SKSE\MCMReplacer\pinned.txt` and `names.txt`, the same in every save.

## Prisma UI or Magelight UI

The menu works with either. With only one of them installed it uses that one. With both, it uses Prisma UI;
to use Magelight UI instead, open `Data\SKSE\Plugins\MCMReplacer.ini` and set `UIHost = magelight`
(`prisma` forces Prisma UI, `auto` is the default). The page lives in `Data\PrismaUI\views\MCMReplacer`
for both.

## Mod Organizer 2 names

Set `ModNames = mo2` in `Data\SKSE\Plugins\MCMReplacer.ini` and the list shows each mod under the name of its
Mod Organizer 2 folder instead of the name the mod gives its menu. Your own names from "Rename" still come first.

## Settings folder (Mod Organizer 2 profiles)

The settings and profiles are kept in `Documents\My Games\Skyrim Special Edition\SKSE\MCMReplacer`. Set
`SaveLocation = data` in `Data\SKSE\Plugins\MCMReplacer.ini` to keep them in `Data\SKSE\MCMReplacer` instead:
Mod Organizer 2 then puts them in Overwrite, so you can move them into a mod and keep one set per MO2 profile. On
the first start with `data` the settings from Documents are copied over.

## Make your own look

A look is one .css file in `Data\PrismaUI\views\MCMReplacer\themes`. Every .css file there shows up as a button
under Profiles & Saving > Look, named after the file. Copy one of the files that come with the mod, give it a new
name and change the colours. Most of a look is the list of variables at the top (`--bg`, `--text`, `--accent`,
...); the full list with the default values is at the top of `index.html`. A look made as its own small mod with
your mod manager stays when you update MCM Replacer.

## Translations

Profiles & Saving > Language switches the menu's own texts (buttons, the Profiles & Saving page, dialogs) at once.
English, French (by KolimaSky) and Russian (by 64Saratov) come with the mod. Mod names and the MCM pages themselves are never changed by
it - they come from the mods and their own translation files.

Add a language: copy `Data\PrismaUI\views\MCMReplacer\lang\French.js` to a new file in the same folder (plain file
name, e.g. `German.js`), set `name` to the text for its button (e.g. "Deutsch") and replace the French texts. `exact`
holds whole texts, `attrs` tooltips and the search field, `patterns` texts with numbers or names in them. A text missing
from the file stays English. Made as its own small mod with your mod manager, a language stays when you update MCM Replacer.

One language for several mods: with the free Polyglot translation framework installed (optional, its own mod), the
Language page gets an "All mods" row. It switches this menu and every other mod that uses Polyglot (e.g. Heartbound,
Legende) at the same moment, without a restart. F1 > Polyglot shows the same choice, there also for each mod on its
own. German and Russian for this menu also come as Polyglot files (`Data\SKSE\Plugins\Polyglot\MCMReplacer\GERMAN.txt`,
`RUSSIAN.txt`); German is used only when Polyglot is installed. A file of your own in the lang folder always wins over the Polyglot file. Without
Polyglot everything works as in 1.0.9: the choice is kept in `MCMReplacer\lang.txt` and changes only this menu.
`tools\check_translations.py` in the source checks that a translation keeps every placeholder.

## Install / uninstall

Install with your mod manager. You can add or remove it at any time, also during a playthrough.

Saved settings and profiles are kept outside your saves in
`Documents\My Games\Skyrim Special Edition\SKSE\{{FOLDER}}\`. Delete that folder to start from scratch.
The log is `Documents\My Games\Skyrim Special Edition\SKSE\{{FOLDER}}.log`.

## Compatibility

- Works with any SkyUI MCM, including mods that use MCM Helper and patched SkyUI config scripts
  (e.g. MCM Recorder).
- Other mods that restore MCM settings (MCM Recorder playback, MCM Save Restore and similar) do the
  same job; use only one of them for restoring, or they set the same options twice.
- Tested on Skyrim SE 1.5.97 with about 160 MCMs. The Anniversary Edition build is the same DLL but has
  not been tested in game yet; please report problems. The Skyrim 1.7 beta is built from the same source
  for 1.7.104 but has not been tested in game at all.

## Known limits

- Images that some mods show on their pages (SkyUI custom content, e.g. a logo page) are not drawn.
- The first new game with a profile is slower: the menu learns how every mod looks in a fresh game. From the
  second new game on only the mods with different values are opened.
- Start buttons are found only on short pages (a start option with hardly anything else on the page),
  to avoid pressing normal options. Press any other start button once yourself; it is remembered for
  the next new game.

## Changelog

- 1.1.4: New: SaveLocation in MCMReplacer.ini - `data` keeps settings and profiles in Data\SKSE\MCMReplacer, so
  Mod Organizer 2 catches them in Overwrite (one set per MO2 profile). Default stays Documents.
- 1.1.3: New: Russian translation by 64Saratov - the menu (lang\Russian.js, works without Polyglot) and a Polyglot
  file (RUSSIAN.txt). New: an in-game guide for Mod Atlas (optional).
- 1.1.2: Fix: opening the journal and closing it again right away could crash the game
- 1.1.1: Fix: restoring a drop-down option could crash the game when the saved entry was no longer in that option's list
  (seen with The New Gentleman: each race group has its own list, and an index from a longer list crashed TNG). Such an
  option now keeps its current value and the log says so.
- 1.1.0: New: works with the Polyglot translation framework (optional) - an "All mods" row on the Language page
  switches this menu and every mod that uses Polyglot (Heartbound, Legende) at once, without a restart. New: German
  (used with Polyglot). Without Polyglot nothing changes.
- 1.0.9: New: language switch under Profiles & Saving > Language; a language is one small file in the lang folder.
  New: Profiles & Saving > Removed mods: uninstalled mods that still have saved settings, with a Forget button
  (see Translations). French translation by KolimaSky included.
- 1.0.8: Fix: when a mod reset its page later (after a short wait, a message box or from an event - ForcePageReset),
  the page was only redrawn at the next click. It is redrawn right away now.
  New: text size for the whole menu (Profiles & Saving > Text size, 90 to 150 %).
  Fix: a mod name with accents saved in the old Windows encoding (e.g. French) broke the mod list: with
  Magelight UI it stayed empty, with Prisma UI accented names showed wrong. All texts are proper UTF-8 now.
  Fix (Magelight UI): in the key dialog no keyboard key was taken and Esc did nothing - only mouse buttons
  could be bound. Some Magelight versions do not tell the menu that it runs on Magelight; the DLL tells it now.
  Fix: a mod with very many pages (e.g. Completionist with its patch categories) filled the whole window
  with page tabs, so its options could not be reached. The tab row now scrolls and keeps the current page in view.
- 1.0.7: Optional launcher button in Risa's All In One Menu (Nexus 183829): with Risa installed, its launcher gets a
  "Mod Configuration" button (and a Risa hotkey if you set one) that opens this menu. Without Risa nothing changes.
- 1.0.6: Fix: key options could not be unbound. A click on "Cancel" or "Unmap key" in the key dialog was taken as the new key
  (left mouse button) - the left mouse button is never bound now, it only clicks the buttons. And like in SkyUI, the Wait key
  (T) or the controller's Back button over a key option unbinds it (only where the mod allows unbinding).
  The mouse wheel scrolls faster (120 px per notch, ScrollStep in MCMReplacer.ini). Key options bound to a virtual key of
  Beyond VirtualKey show "Virtual key" instead of a number.
- 1.0.5: engine for the separate mod "MCM Replacer - SKSE Menu Framework Edition", which shows the MCMs inside SKSE
  Menu Framework (only a different look: the MCMs and their logic stay as they are). Key names Space, Caps Lock, Scroll Lock and the
  stick buttons are shown in English. Fix: info texts that write "\n" for a new line (e.g. A Matter of Time) showed
  a literal "\n" - it is a line break now.
- 1.0.4: fix: with Magelight UI, binding a key (e.g. OStim "Scene start") waited for a key that never came -
  the keyboard seemed dead, only mouse buttons worked. The page now catches the key itself; Esc cancels.
- 1.0.3: colours and bold/italic text on MCM pages are drawn (before, a coloured text from a translation file
  showed its raw `<font color=...>` tag). MCM Helper lists are found even when a translator mod changes the
  option's text (e.g. Wayfarer's Glance "Style"), and lists a mod fills from its script (SetMenuOptions) show
  too. Optional: Mod Organizer 2 folder names in the list (`ModNames = mo2`).
- 1.0.2: your own list order and names: pin mods to the top, change their order, rename them.
  Menu and enum options of MCM Helper mods show their entries again (before: an empty list with only
  "Cancel", e.g. Fair Exchange "Basket Display", TrueHUD). MCM Helper sends these entries straight to SkyUI's
  Journal Menu, so they are now read from the mod's config.json. Saving and restoring works for them as well.
- 1.0.1: the mod list is sorted by the names you see (translated, without the spaces and signs some mods put in front). Before, mods with a translated name were listed first.
  Six looks to pick from (Profiles & Saving > Look), and your own as .css files.
  Works with Magelight UI as well as Prisma UI (UIHost in MCMReplacer.ini).
  Separate untested beta file for Skyrim 1.7.104.
- 1.0.0: first release.

## Credits

- SKSE team, SkyUI team, Prisma UI, Severause (Magelight UI, MIT), Exit-9B (MCM Helper, whose config.json
  menus are read), Risa (Risa's All In One Menu, integration header RisaMenuIntegrationAPI.h, MIT),
  CommonLibSSE-NG, Address Library.
- KolimaSky: the translation idea and the French translation.
- 64Saratov: the Russian translation.

Author: {{AUTHOR}}

## License

{{NAME}}
Copyright (C) 2026 {{AUTHOR}}

The code of this mod ({{FOLDER}}.dll, the Papyrus script and the menu page) is free software: you can
redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free
Software Foundation, either version 3 of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with this program ({{FOLDER}}-LICENSE.txt).
If not, see https://www.gnu.org/licenses/gpl-3.0.html

{{FOLDER}}.dll is built with CommonLibSSE-NG (GPL-3.0), https://github.com/alandtse/CommonLibSSE-NG
Complete source code: https://github.com/IvarsLegacy/{{FOLDER}}
