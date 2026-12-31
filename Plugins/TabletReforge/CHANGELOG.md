# Changelog

## 1.2.1

- New: "Relics in your bag" reforges the relics you carry, three of one kind at a time, and leaves the results in your bag. Your stash is not used. Tick the kinds of relics and the modifiers to keep, open the Forgemaster's Bench (or stand near it) and press the button. Reforging destroys the three relics, so make the first run with a few cheap ones.
- It uses only identified Magic relics, never unique, corrupted, mirrored or Sanctified ones, and keeps every relic with a modifier it does not know. It presses Reforge only after the game itself has switched that button on for exactly these three relics; anything unexpected stops it with the reason. It needs POEFixer 438 or newer.
- Nothing changes in the tablet cycle.

## 1.2.0

- Built with the plugin SDK headers of POEFixer 438. Nothing changes in what the plugin does.

## 1.1.9

- The cycle no longer stops after it goes to the next stash page with "the hovered stash tablet could not be checked within 20 seconds". A page the game had just loaded could be taken for a guild stash tab for a moment. A page that is lost is now selected again.

## 1.1.8

- When the cycle stops because of what is in your clipboard, for example a screenshot, the message says so and what to do: copy any short text and start again.

## 1.1.7

- The bench is found in game windows higher than about 1520 pixels (2560x1600, 4K).
- The cycle no longer stops when the stash or the bench opens during a click, when a returned tablet switches the stash's subtab, or when a result is identical to a tablet still planned.
- Start works after you stopped a cycle with the POEFixer menu open. Without a character in the game it says what is missing.
- Your categories and keep filters are no longer lost when the settings file is locked or damaged at the start.
- A Forgemaster's Bench window the plugin does not recognise is named as such, instead of asking you to close your inventory.
- Tablets returned to the stash are no longer left out of later passes of the same cycle.
- Ctrl or the left mouse button no longer stays pressed when POEFixer pauses the plugin in the middle of a click.
- The bonus list names every tablet modifier of the game. Transfer speed 0 is slower than 1 again.

## 1.1.6

- Path of Exile 2 patch 1.0.1: the list of the game's tablet modifiers follows the patch (new: "Cannot be applied to Hunting Grounds").

## 1.1.5

- The cycle no longer waits at the stash with "Waiting for the Tablets subtab of the selected stash tab"
  while the Tablets subtab is shown. With the stash tab list expanded beside the stash and a stash tab
  named with a single digit from 1 to 6, the plugin counted that list as a seventh page button of the
  Tablets subtab, never found the subtab's controls and stopped after 20 seconds. The page buttons and
  the category buttons are now taken only from the Tablets subtab itself, so the tab list, its tab names
  and anything else on screen beside the stash no longer count.
- A stash tab you named "Tablets" in the expanded tab list is never taken for the Tablets subtab.
- With the Trials subtab of your Fragment stash tab shown, the cycle now clicks the Tablets subtab instead
  of waiting.
- While POEFixer cannot tell which stash tab is shown, the cycle keeps to the Tablets subtab of the tab it
  clicked: the Tablets subtab of another Fragment stash tab is no longer taken for it.
- The Tablets subtab is found in game windows under about 680 pixels high too: its size checks follow the
  window height.
- A category of the Tablets subtab counts even when the game draws it without its number, so the cycle
  never clicks the category next to the one it means.
- "Tablet stash tab" setting: type the name of your Fragment stash tab, the one with the Fragments,
  Tablets and Trials subtabs. A name no tab has now holds the cycle with a line saying so (it stops after
  20 seconds), instead of the cycle quietly working in another tab.
- Automatic choice (the setting empty), when POEFixer can tell which stash tab is shown: a tab named like
  Tablets that has no Tablets subtab, such as a normal tab where you keep tablets, is skipped and the next
  tab named like Tablets or Fragments is tried;
  when none is left, the cycle stops after about 2 seconds with a line naming the tab, instead of waiting
  20 seconds.
- When your Tablet stash tab is not on screen and the tab list cannot be opened to click it, the cycle
  stops after about 2 seconds with a line saying so instead of waiting 20 seconds.
- When the Tablets subtab is shown but its controls are not recognized yet, the status line now says it
  waits for the page controls, instead of asking you to select the subtab you already see.
- The bench is called the Forgemaster's Bench in every text, as in Path of Exile 2 1.0.
- Diagnostics: a recording now also writes the last stash walk that failed when the cycle stops
  (config/tablet-stash-discovery.txt), and each sample lists the cycle's last stash walk (its size, what
  the size limits cut, the window size) and the tabs the automatic choice skipped.

## 1.1.4

- Path of Exile 2 1.0: the tablet and bench names and the tablet mod list are regenerated from the 1.0 game data in all ten languages.

## 1.1.3

- Built with the current plugin SDK headers (desktop 396: the Well of Souls offers; desktop 395: merchant tab listings and item granted skills). Nothing changes in what the plugin does.

## 1.1.2

- The cycle no longer stops at the stash with "POEFixer cannot tell which stash tab is active" when your
  Tablet stash tab is selected and its Tablets subtab is shown. On some stashes POEFixer cannot tell which
  stash tab is shown (seen with many tabs, "(Unavailable)" tabs and the tab list expanded): the cycle now
  clicks your Tablet stash tab and, once that click went through, goes on as soon as it sees the Tablets
  subtab with its tablet grid, or selects the Tablets subtab when another subtab is shown. For the rest of
  the stash visit it works only in that Tablets subtab and does not click the tab again; when another tab
  (or another Fragment tab) is shown meanwhile, it clicks your Tablet stash tab again and goes on only
  once that same Tablets subtab is back. It clicks the tab 8 times at most per stash visit, then stops and
  asks you to check the "Tablet stash tab" setting. When your Tablet stash tab is not on screen to be
  clicked, the cycle still looks for its Tablets subtab and, if it is not shown, stops after a moment with
  a line saying so instead of waiting 20 seconds. No tablet is clicked before the Tablets subtab and its
  page are found, as before.
- While POEFixer cannot tell which stash tab is shown, a stash tab or tab list entry that you named
  "Tablets" is never taken for the Tablets subtab of your Fragment stash tab, also with the tab list
  expanded.
- A Diagnostics recording now lists every stash tab POEFixer sees (its name, whether it is the shown one,
  whether it is on screen), so a report shows what the plugin saw.

## 1.1.1

First release maintained by POEFixer, adopted from v1sualxD's Tablet Reforge 1.1.0. Thank you, @v1sualxD, for the plugin and the whole stash-to-bench cycle.

- Now part of the POEFixer plugin catalog: install and update it from the Plugin Manager.
- Works with every game client language: the Reforging Bench, the Tablets subtab and Sanctified
  tablets are found by the game's own texts in the client's language.
- When the Fragment stash tab shows another subtab (Fragments, Trials), the cycle selects its Tablets
  subtab itself; when it cannot find the button, the status line asks you to select it.
- New setting "Tablet stash tab": the name of the stash tab that holds your tablets; empty picks a
  tab named like Tablets, else one named like Fragments.
- The plugin's texts follow the POEFixer program language (ten languages).
- New settings tab in the POEFixer style: the Start button and the status line at the top, cards for
  categories, withdrawal and keep filters, a tooltip on every control, the transfer speed explained
  with the pause and click length it gives, a clear warning that the return step moves every item of
  your bag, and Diagnostics like in the other POEFixer plugins.
- A new install ticks no category, so the first Start never withdraws every tablet at once.
- Safer input: at the stash the cycle lets go of Ctrl and the mouse button when the game loses focus;
  when you come back it never repeats an interrupted click but selects the stash page again and checks
  the tablet again before any click on the stash (a withdrawal that may have reached the game is only
  confirmed from your bag); at the Reforging Bench a focus loss stops it (take any tablets left in the
  bench); the time away does not count against a click still being confirmed. It stops when the mouse is moved during a click or while a tablet is checked, or when
  an item is held on the cursor.
- The cycle can no longer wait forever: repeated stash, bench and tab clicks stop after 8 tries, and a
  step that waits for something that never shows stops after 20 seconds with a line naming it.
- The POEFixer window is never minimized when it also shows the in-game overlay; the cycle asks you to
  close the menu instead.
- The status window shows in game only while a cycle runs and for a few seconds after it ends, and it
  never catches the cycle's own clicks.
- Your clipboard is put back after a tablet's text was checked, only over the game's copy of that
  tablet: also when the cycle stops in the moment the game copies, when you switch away from the game
  right after the copy, when the game copies late (up to 5 seconds after, also after a stop), or when
  a clipboard history holds the clipboard open for a moment. Anything else, what another program
  copied or an item you copy yourself in the game, is kept.
- A stash tablet is Ctrl-clicked only when a reading of the game taken after its Sanctified check shows
  its page on screen with the same tablet in the checked cell, so a page the game switched late is
  never clicked into. Two pages that hold the same cells are never mistaken for each other, also when
  the page changed while the game was in the background.
- The stash discovery file is written only during a debug recording.
- Tablets already in your bag at Start go back to the stash first, also when the cycle opens the stash itself; the scan takes the eligible ones out again with the Sanctified check every stash tablet gets, so a Sanctified tablet in your bag is never reforged. The settings tab says so.
- A withdrawal and a bench transfer must move exactly the chosen tablet (the same mods and values), not merely one of the same kind; a changed stack or tablet in the bag is noticed. A tablet's mods are read again before it is taken and when a result arrives, never taken from another item that was in the same place before.
- A tablet found Sanctified by its tooltip or text stays excluded for the whole cycle, and a result of the cycle is never reforged again in the same cycle.
- Clicks land only in Path of Exile 2: a POEFixer window or another program under the cursor stops the cycle without a click; so does Ctrl, Shift, Alt, the Windows key or any mouse button held during a click (other keys are not checked). A click on the stash or the bench in the world reads the mouse, the keys and the window under the cursor again right before its button goes down, after the stash or the bench was found again.
- A click on a stash category, page or tablet goes down only while that control is still shown where the cycle found it, and a click on a stash tab only while the stash is open and that tab is still under the cursor; after the return step the stash controls are found again, so a click never lands on another subtab's items.
- An item held on the mouse cursor is detected at Start, before every click on the stash or the
  bench in the world, before the first click once the stash or the bench has opened or the game is
  back after a pause, and after every tablet moved.
- A click on the stash or the bench in the world waits while your inventory is open, so it cannot land
  on an item there; it goes down only once fresh readings show the inventory closed and the stash or
  the bench still under the cursor. It also waits while the passive skill tree, the game menu or the
  character panel is open; the status line says to close them with their own key or button, since Esc
  stops the cycle.
- Another POEFixer automation that starts during the cycle stops it at once.
- The Sanctified check trusts only the hovered tablet's own tooltip, one that appeared after the
  cursor reached it: a text already on screen, the stash window (category labels, tab names), the
  chat and the stash's labels in any game language never stand for it. "Not Sanctified" needs two
  agreeing looks at the tooltip and no Sanctified line anywhere in the game interface, and a look that
  could not read the whole interface (a text too long to read included) never decides. A Sanctified word elsewhere on screen (a chat
  line, a stash tab name, an item on the ground) never marks a tablet Sanctified by itself. Otherwise the copied text decides, only when it is the game's own copy of that tablet with
  its rarity line; when that cannot decide either, the tablet stays in the stash.
- A tablet whose mods cannot be read correctly (an identified Magic or Rare tablet without any prefix
  or suffix, or with more than it can have, as when POEFixer does not read a new game version
  correctly yet) is never taken: it stays in the stash and the cycle stops with a line naming it,
  instead of ignoring the mods you keep.
- The clipboard is left alone when it holds more than 8 MB or a format that cannot be put back; the cycle stops instead of copying the tablet text.
- Esc stops the cycle only when you press it, never from the Esc the cycle sends itself, and a quick
  press right after the cycle's own Esc still counts.
- Much lighter on the frame rate: nothing is read while no cycle runs, each tablet's mods are read once, and the stash page and tooltip are searched only where needed.
- A POEFixer older than 366 is told so at Start instead of running a cycle that cannot see the stash.
- Settings are saved once you stop changing them, not on every frame of a slider; a change made just
  before enabling the plugin or quitting is kept.
- A saved keep mod that this version's mod list does not know keeps its category's tablets in the
  stash instead of protecting nothing; the Keep filters card names it and can remove it.
- A mod on a tablet that the Keep filters card does not offer keeps that tablet in the stash while its
  category has keep mods selected, instead of taking a tablet whose kept mod now reads under another
  name. A mod the game no longer rolls (an old tablet) just keeps it; for a mod the game data of this
  version does not have (a game patch renamed or added it) the cycle stops with a line naming the mod.
- The keep rule is exactly what the Keep filters card shows: a required-mod group or value range from
  a copied Tablet Helper settings file is not applied.
- Inventory readings the cycle asks for are asked for again when another plugin's scan pushes them
  aside, so busy plugins no longer make the cursor checks time out.
- Holding a key or a mouse button during the stash scan no longer makes the plugin search the game
  interface on every frame, and neither does a click on the stash that waits for a game panel to close
  or a key to be released.
- A full bag without tablets of the cycle now stops with "no free cell", not with a missing trio.
