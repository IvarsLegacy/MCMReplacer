# MCM Replacer - SKSE Menu Framework Edition

Every SkyUI MCM inside SKSE Menu Framework (F1 by default): MCM Replacer > Mod settings. This is the only menu of this
mod - there is no extra menu window. The pause menu's "Mod Configuration" stays SkyUI's normal panel.

## What this is - and what it is not

- **It shows the MCMs inside SKSE Menu Framework.** Behind it runs the engine of MCM Replacer (included, nothing else
  to install): it talks to each mod's MCM script, and saves and restores your settings.
- **The MCMs do not become native SKSE Menu Framework pages.** An MCM is a Papyrus script inside its mod. That script
  decides which options exist and what a click does. This mod shows that script's page inside SKSE Menu Framework and
  passes your clicks back to it. The logic of the mod is not changed. A real native page would mean rewriting each
  mod's menu by hand in C++, one mod at a time, so it cannot be done for all mods at once.
- **It does not touch other SKSE Menu Framework pages.** Mods that already have their own page in SKSE Menu Framework
  keep it as it is; this mod adds its own section and nothing else.
- **Saving comes from this mod, not from SKSE Menu Framework.** SKSE Menu Framework has no saving of its own for MCMs.
  Each mod still keeps its values where it always does (in the save, or in its INI for MCM Helper mods); this mod also
  writes every change to its own file and restores it after loading a save or in a new game.
- A page opens as fast as the mod's script answers.

## Requirements

- SKSE Menu Framework
- SkyUI (the mods' MCM scripts need it), SKSE64, Address Library for SKSE Plugins
- Skyrim SE 1.5.97 or AE 1.6.x (main file, one file for both). For Skyrim 1.7.104 there is an untested beta file;
  it needs a version of SKSE Menu Framework that runs on 1.7.

Prisma UI or Magelight UI is not needed. Optional: Polyglot - In-Game Translation Framework. With it, this menu shows
the language picked for MCM Replacer in F1 > Polyglot (German and Russian included, switched live). Optional: Mod Atlas shows an in-game guide to this menu.

## With MCM Replacer

Do not install both. This edition contains the same MCMReplacer.dll; if you also want MCM Replacer's own menu
(Prisma UI / Magelight UI), install MCM Replacer and let it overwrite this mod's files - then you have both menus,
sharing the same saved settings. Your saved settings (Documents\My Games\Skyrim Special Edition\SKSE\MCMReplacer, or Data\SKSE\MCMReplacer with SaveLocation = data in MCMReplacer.ini)
are the same for both, so you can switch between them.

## What you can do in it

- Mod list with search, pinned mods and your own names; hidden mods behind "Show N hidden".
- All pages and option types: toggles, sliders, menus, text input, colors, key maps, buttons, mod messages.
- Right-click an option for its default value; the info text of the option under the mouse is shown below.
- "Restore on load", "Forget saved", pin / unpin and order, rename, hide, start button mode.
- Profiles & Saving: restore now, save / load / delete profiles, start profile for new games, start buttons.
- Key maps: press the new key (keyboard, mouse or controller); Esc or the controller's Back button cancels.

The look comes from SKSE Menu Framework and its themes.

## Credits

- SKSE Menu Framework by Thiago099 (its public header `SKSEMenuFramework.h` is included to talk to it).
- JSON for Modern C++ by Niels Lohmann (MIT).
- Risa's All In One Menu by Risa: MCMReplacer.dll includes its integration header RisaMenuIntegrationAPI.h (MIT).
- 64Saratov: the Russian translation (Polyglot file RUSSIAN.txt).
- CommonLibSSE-NG. Licensed under GPL-3.0; source code: https://github.com/IvarsLegacy/MCMReplacer (folder smf).

## Changelog

- 1.0.8: Includes MCM Replacer 1.1.4. New: SaveLocation = data in MCMReplacer.ini keeps settings and profiles in
  Data\SKSE\MCMReplacer (Mod Organizer 2 Overwrite) instead of Documents.
- 1.0.7: Includes MCM Replacer 1.1.3. New: Russian translation by 64Saratov (with Polyglot). New: an in-game guide for
  Mod Atlas (optional).
- 1.0.6: Includes MCM Replacer 1.1.2. Fix: opening the journal and closing it again right away could crash the game.
  Fix: restoring a drop-down option whose saved entry is no longer in its list could crash the game (The New Gentleman).
- 1.0.5: New: languages through Polyglot (optional): this menu follows the language picked for MCM Replacer in
  F1 > Polyglot, German included. Without Polyglot nothing changes. Includes MCM Replacer 1.1.0.
- 1.0.4: New: Profiles & Saving > Removed mods. Mods you uninstalled that still have saved settings are listed there
  with a Forget button; before, every load reported them as not found and they could not be cleared in the menu.
  Needs MCM Replacer 1.0.9 (included).
- 1.0.3: Fix: when a mod reset its page later (after a short wait, a message box or from an event - ForcePageReset),
  the page was only redrawn at the next click. It is redrawn right away now. Needs MCM Replacer 1.0.8 (included).
  Fix: accented texts saved in the old Windows encoding (e.g. French) are converted to proper UTF-8.
- 1.0.2: Fix: on pages with two columns the values of the right column were not shown (they were drawn outside the
  window) - for example True Directional Movement's Target Lock key. Needs MCM Replacer 1.0.7 (included).
- 1.0.1: Fix: key options could not be unbound. A click on "Cancel" or "Unbind" in the key dialog was taken as the new key
  (left mouse button) - the left mouse button is never bound now, it only clicks the buttons. And like in SkyUI, the Wait key
  (T) or the controller's Back button over a key option unbinds it (only where the mod allows unbinding). The key dialog has a Cancel button.
  Key options bound to a virtual key of Beyond VirtualKey show "Virtual key" instead of a number.
  Needs MCM Replacer 1.0.6 (included). New: untested beta file for Skyrim 1.7.104.
- 1.0.0: first version.
