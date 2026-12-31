# Tablet Reforge

Current version: 1.2.1

Requires POE2Fixer 366 or newer.

A POEFixer plugin for Path of Exile 2 that reforges your **Precursor Tablets** for you. One press
of **Start automatic cycle** in your hideout takes the tablets of the categories you pick out of your
stash, reforges them three at a time at the **Forgemaster's Bench** and puts the results back, until no
trio is left.

It can also reforge the **relics you carry in your bag** (the relics of the Trial of the Sekhemas), without
using the stash: see "Relics in your bag" below.

## What the cycle does

1. Opens your stash, the **Tablets** subtab of your Fragment stash tab, and walks the pages of the
   categories you ticked, six pages each. When that tab shows another of its subtabs (Fragments,
   Trials), the cycle clicks the Tablets subtab (the button beside the Fragments one); when it cannot
   find that button, the status line asks you to select the subtab, and the cycle stops after 20
   seconds if it stays hidden.
2. Ctrl-clicks their eligible tablets into your bag: identified Magic and Rare tablets with enough
   uses left that have fewer of the mods you chose to keep than *Minimum matched* asks for (with no
   mod chosen for a category, every tablet of it qualifies). Sanctified tablets always stay in the
   stash (each tablet's tooltip, or else its copied text, is checked before it is moved).
   **Tablets already in your bag when you press Start go back to the stash first**: the scan then
   takes the eligible ones out again with the same checks as every stash tablet (the Sanctified
   check included) and reforges them with the rest.
3. Closes the stash, opens the Forgemaster's Bench, reforges trios of the same category and rarity and
   takes each result. A result is never reforged again in the same cycle, and a tablet found
   Sanctified stays excluded for the whole cycle wherever it lies.
4. Goes back to the stash, Ctrl-clicks **every item of your bag** into it and continues with the
   next pages, until no compatible trio remains.

Stand in your hideout with your stash and the Forgemaster's Bench in view, your inventory and other game
panels closed, before you start. A small status window in the top-left corner of the game shows what
the cycle is doing while it runs and for a few seconds after it ends.

## Safety

- **The return step moves your whole bag.** When it returns the results, the cycle Ctrl-clicks every
  item in your bag into the stash, not only tablets. Keep nothing in your bag that you want to carry.
- **Esc stops the cycle** at any time. Recover any tablet left in the bench before you start again.
- **At the stash** the cycle pauses while Path of Exile 2 is not the window in front: it lets go of
  every key and mouse button it holds. An interrupted click is never sent again as it was: when you
  come back (the click that brings the game back may switch the stash page), the cycle first checks
  that nothing is on the mouse cursor (an item on it stops the cycle), then selects the stash tab, the
  category and the page again and checks the tablet again before any click on the stash. A withdrawal
  that may already have reached the game is only confirmed from your bag, never clicked again. The
  time away does not count against a click it is still confirming.
  **At the Forgemaster's Bench** losing the focus, or opening the POEFixer menu, stops the cycle instead:
  take any tablets left in the bench before you start again.
- It stops instead of guessing: when you move the mouse during a click or while a tablet is checked,
  hold Ctrl, Shift, Alt, the Windows key or any mouse button during a click (other keys are not
  checked), hold an item on the cursor (checked at Start, before every click on the stash or the bench
  in the world, before the first click once the stash or the bench has opened or the game is back after
  a pause, and after every tablet moved), change area, or when a stash page, the bench or a transfer
  cannot be confirmed, it stops with a line that names the reason. A step that waits for something that
  never shows stops after 20 seconds in the game.
- Another POEFixer automation (memory trade, Manual Buy, the auto-stash trip, trade recovery) that
  starts during the cycle stops it at once.
- A click on the stash or the bench in the world waits while your inventory is open, so it cannot
  land on an item there: its button goes down only after fresh readings show the inventory closed and
  the stash or the bench still where the cursor was moved. It also waits while the passive skill
  tree, the game menu or the character panel is open: the status line asks you to close them with
  their own key or close button (Esc stops the cycle), and after 20 seconds of waiting the cycle
  stops. Other panels are not detected: close them before you start.
- A click is sent only into Path of Exile 2: when a POEFixer window or another program is under the
  mouse cursor at that moment, the cycle stops without clicking. For a click on the stash or the bench
  in the world, the mouse position, the modifier keys and mouse buttons you hold, the game in front and
  the window under the cursor are read again after the stash or the bench was found again, right before
  the button goes down. A click on a stash tab button goes down only while the stash is still open and
  that tab is still shown under the cursor.
- A click on a stash category, page or tablet goes down only while that control is still the one the
  cycle found, shown where it found it: the game can show another subtab after the return step, and
  the cycle then finds the stash controls again (selecting the Tablets subtab again) before any click.
  After every return step the stash controls are found again before the next page.
- A tablet in the stash is Ctrl-clicked only when a reading of the game taken after its Sanctified
  check shows the page the cycle read it from on screen, with that same tablet (the same mods) still in
  the checked cell. The game applies clicks in order, so by the time of that check a page switch the
  cycle asked for earlier has taken effect, however late the game applied it: when the page on screen
  is not the one the cycle read, nothing is clicked and the cycle stops after 20 seconds with the
  tablet still in the stash. A page counts as shown only after a reading taken after the page click
  shows its grid on screen, so two pages that hold the same cells are never mistaken for each other.
- A tablet whose mods cannot be read correctly is never taken: an identified Magic tablet shows one
  or two prefixes and suffixes, a Rare one one to six. A tablet that shows none (or more), as when
  POEFixer does not read a new game version correctly yet, would look like a tablet without the mods
  you keep; it stays in the stash and the cycle stops with a line naming its category and page. A
  tablet whose prefixes and suffixes were all removed reads the same way: take it out of the Tablets
  subtab to run the cycle.
- A withdrawal and a bench transfer must move exactly the tablet the cycle chose (the same mods and
  values), never merely a tablet of the same kind. A tablet's mods are read again right before it is
  hovered in the stash and when a reforge result arrives: the game reuses the memory of an item that
  moved or was used up, so a reading kept from earlier is never taken for the tablet there now.
- A tablet is judged by its own tooltip next to the mouse cursor, and only by a tooltip that
  appeared after the cursor reached that tablet. A text that was already on screen, anything inside
  the stash window (its category labels, your tab names) or the chat, and the stash's own labels in
  any game language never stand for it. A tablet counts as not Sanctified only when two looks a
  moment apart find the same tooltip unchanged and no Sanctified line anywhere in the game interface
  (when the cycle looks at the remembered tooltip element alone, its second look reads the whole
  interface for the Sanctified line); a look that could not read the whole game interface (a very
  busy screen, or a text in it too long for POEFixer to read) never decides. A tablet counts as Sanctified by its tooltip only when the Sanctified
  line is in that tooltip: the word elsewhere on screen (a chat line, a stash tab name, an item label
  on the ground, such as "Sanctified Fossil") decides nothing, and the copied item text decides
  instead. When the tooltip cannot be proven to be the tablet's own, the cycle copies the item text
  (Ctrl+C) instead. The copied text counts only
  when it is the game's own copy of that tablet (naming its base and its rarity line in the game's
  language); a text another program put on the clipboard stops the cycle. When the copy cannot
  decide either, the cycle stops and the tablet stays in the stash.
- After a copied item text your clipboard is put back, but only over the game's copy of the checked
  tablet (a text in the game's item format that names the tablet's base): also when the cycle stops in
  the moment the game copies, when you switch away from the game right after the copy, when the game
  copies late (it is waited for up to 5 seconds after the copy, also after the cycle stopped) and when
  a clipboard history or manager holds the clipboard open for a moment (the cycle tries again for two
  seconds). Anything else that replaced it is kept and your old content is not put back: what another
  program copied, and any other text, an item you copy yourself in the game included. Within those 5
  seconds a tablet of the same kind that you copy yourself counts as the game's copy and is replaced by
  your old content. When the plugin is disabled or unloaded, a copy the game has not made within a
  quarter of a second is no longer waited for. If your clipboard holds more than 8 MB or a
  picture-type format it cannot keep, the cycle stops instead and leaves your clipboard alone.
- Esc stops the cycle only when you press it, also right after the Esc the cycle sends itself (to
  close the stash or the bench), which never stops it.
- All input goes through the game like your own mouse and keyboard. To give the game the focus at
  Start, the cycle minimizes the separate POEFixer menu window (never the window that shows the in-game
  overlay); a menu open over the game you close yourself with its hotkey, the status line asks for it.
  Nothing else is changed.

## Relics in your bag

**This is new: make the first run with a few cheap relics and watch what it does.** Reforging destroys three
relics for good.

1. Put the relics you want to use up into your bag. Open the Forgemaster's Bench, or stand near it in your
   hideout with your inventory closed: the plugin then opens it itself.
2. In the plugin's tab, on the card **Relics in your bag**, tick the kinds to use (Urn, Seal, Amphora, Vase,
   Coffer; a new install ticks none) and, under *Modifiers to keep*, the modifiers a relic must not be used up
   with. *Minimum matched* sets whether one ticked modifier keeps a relic or both of its modifiers have to be
   ticked.
3. Press **Reforge relics in my bag** and leave the mouse alone. The run takes three relics of one kind at a
   time and leaves every result in your bag. It ends when no three usable relics of one kind are left. It never
   takes anything from your stash and never empties your bag. An open stash is closed first.

What it uses, and what it never touches:

- Only relics that are identified and Magic (the game has no Normal or Rare ones), three of the same kind. A
  Seal never goes together with two Urns, although they can have the same modifiers.
- Never a unique, unidentified, corrupted, mirrored or Sanctified relic, and never a result of the same run.
  Each relic is checked by its tooltip (or its copied text) right before it goes into the bench, as the tablets
  are.
- A relic whose modifiers cannot be read, or that has a modifier this version does not know (a game patch added
  or renamed it), stays in your bag. When nothing can be reforged, the status line counts the relics that were
  kept and why.
- Tapestry and Incense relics are too wide for the bench.

The press itself: the run starts with an empty bench. It moves the three relics in and makes sure that your bag
lost exactly these three and that the bench holds them. Then it waits until the game itself has switched its
**Reforge** button on, which the game does only for three items it accepts, and it looks at that button once
more right before the click. When the button stays off, when something else lies in the bench, when your bag has
no room for the result or when anything changes on the way, it stops without pressing and says why. Relics that
were already moved then lie in the bench: take them out before you start again.

Esc, moving the mouse during a check or a click, a held key or mouse button, another window in front, the
POEFixer menu, a closed bench or another POEFixer automation stops the run, as described under Safety. The
*Transfer speed* setting applies to relics too. The relic run needs POEFixer 438 or newer.

## Settings

**Automatic cycle**: the Start button, the current status line and the warning about the whole-bag
return. The "?" next to the title lists the steps.

**Categories**: the eight tablet categories, in the order of the stash's Tablets subtab (Irradiated,
Ritual, Expedition, Delirium, Breach, Abyss, Temple, Overseer). A new install ticks none; Start asks
for at least one.

**Withdrawal**
- *Minimum uses*: only tablets with at least this many uses left are withdrawn and reforged
  (1 to 10).
- *Transfer speed*: how fast the three tablets of a trio are moved from your bag into the bench,
  0 the slowest, 50 the fastest (default 15). The tooltip shows the pause and the click length it
  gives. Stash and bench clicks keep their own steady pace. Lower it if the game misses a tablet.
- *Tablet stash tab*: the name of your Fragment stash tab, the one with the Fragments, Tablets and
  Trials subtabs; the cycle works in its Tablets subtab. When no tab has this name, the cycle says so
  and clicks no stash tab and no item. Empty = automatic: a tab named like Tablets (in any game
  language), else one named like Fragments; when POEFixer can tell which stash tab is shown, a tab that
  shows no Tablets subtab is skipped, and the cycle stops naming the tab when none is left.

**Keep filters**: per category, the mods whose tablets stay in the stash and are never reforged, and
how many of them a tablet needs to stay (*Minimum matched*). That is the whole rule: a required-mod
group or a value range that a settings file copied from Tablet Helper may carry is not applied (either
would keep fewer tablets than the card shows). The search finds a mod by its name in
the program language, its English name or its id. A saved mod this version's list does not know (one
saved by another version of the plugin whose list named it otherwise) counts as present, so it can only
keep tablets in the stash; the card names such mods under their category and removes them with *Remove
unknown mods*. A mod on a tablet that the card does not offer keeps that tablet in the stash while its
category has keep mods selected. When the game still has the mod but no longer rolls it (an old tablet,
for example in a Standard league stash), the tablet just stays, like a kept one. When the game data this
version was built from does not have the mod at all (a game patch renamed or added it), the cycle stops
with a line naming the mod, its category and its stash page: update Tablet Reforge, or run that
category with no keep mods selected until then.

**Relics in your bag**: the button for the relic run with its own status line, the kinds to use, and the
modifiers to keep in the game's own words. The list shows the modifiers the ticked kinds can have; the tooltip
of each names the relics it is found on. A saved modifier this version does not know counts as present on every
relic, so it can only keep relics; the card names such modifiers and can remove them.

**Diagnostics** (collapsed): a live debug recording for a bug report. Start it, reproduce the
problem, stop it; the file is `config/tablet-reforge-live-debug.txt` next to the plugin.

Settings are saved to `config/settings.json` next to the plugin, half a second after you stop
changing them.

Tablet Reforge needs POEFixer 366 or newer (its relic run 438); on an older POEFixer, Start runs nothing and
the status line names the version to install.

## Languages

- **Game client**: every client language Path of Exile 2 offers. The plugin finds the Reforging
  Bench, the Tablets subtab and the Sanctified marker by the game's own texts in the client's
  language.
- **Plugin texts**: the plugin follows the POEFixer program language.

## Install

Install it from POE2Fixer → Plugins → Plugin Manager (one click, updates included), or download `TabletReforge.zip` from [Releases](https://github.com/POEFixer/TabletReforge/releases/latest) and extract it into the POE2Fixer folder (it creates `Plugins\TabletReforge\`). Then enable the plugin in the Plugins tab.

## Build from source

This repository is the plugin folder from the POE2Fixer source tree (`Plugins/TabletReforge/`) together with the host files it compiles against, kept at the same relative paths:

- `POEFixer/plugin_sdk/` - the POE2Fixer Plugin SDK v6 headers (`PluginAbi.h`, `PluginSDK.h`)
- `POEFixer/imgui/` - the Dear ImGui sources the DLL compiles against
- `tools/plugin_i18n/gen.py` - the translation tool: after editing `Plugins/TabletReforge/lang/en.json` run `python tools/plugin_i18n/gen.py Plugins/TabletReforge` (it rewrites the embedded English header); `--gate` checks every language file and the keys the sources use

1. Install Visual Studio 2022 with the "Desktop development with C++" workload (MSVC v143, Windows 10/11 SDK).
2. Open `TabletReforge.sln`, select **Release | x64** and build the solution.
3. The plugin is written to `x64\Release\Plugins\TabletReforge\TabletReforge.dll` (Release builds carry no debug information, see `Directory.Build.targets`).
4. Copy `TabletReforge.dll` into `Plugins\TabletReforge\` next to the POE2Fixer executable, together with `Plugins\TabletReforge\lang` from this repository (same folder names).

## Credits

Originally created by v1sualxD (github.com/v1sualxD/TabletReforge), derived from Tablet Helper by
Omer Faruk ARPA. Maintained by POEFixer. GPL-3.0.

Licensed under GPL-3.0, see LICENSE.
