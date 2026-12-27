---
title: Settings
description: How Swan reads the settings file, and how zooming changes it.
---

# Settings

Both you and Swan write `~/.swan/settings.toml`: you edit it, and zooming changes the text size in it. So Swan never writes the whole file from its own state. It only replaces the one value that changed.

`src/settings/settings.c` has one table with the name, type, limits and default of every setting. Everything else comes from it: the checks, the messages and the comments in a new file. That file works without the rest of Swan. `src/settings/applying.c` connects it to the window, the tabs and the disk.

## Reading

Swan watches `~/.swan`, and makes it at start if it is missing, so a change applies no matter which program saved it. If `settings.toml` is a symlink, Swan also watches the folder of the file it leads to.

The file applies as a whole or not at all. While anything in it is wrong, the last settings that worked stay, and the red dot lists every problem. A missing file is not a problem: it means the defaults.

## Zooming

The window changes at once, but the file only once you stop zooming. The write runs in the background, so a slow disk never holds up the window. Only quitting right after zooming waits for it.

That write and a save of the same file in a tab must never cross, or one would undo the other. So whichever comes second waits. Swan also doesn't read the file while it writes it, because its own older size would replace a newer one in the window.

Swan finds the number through the parser, replaces it in the text, and parses the result before it writes. If the file isn't TOML, or has something else in place of the number, it stays untouched. The new size goes in once the file is right. If somebody else changes the size in the file meanwhile, theirs wins.

If the file is open in a tab, the tab gets the same edit. Its unsaved changes stay unsaved, and saving them later keeps the new size.

## Theme

`theme` sets the appearance of the whole app, not only Swan's own colours. The title bar, start view and dialogs follow it, and the editor hears about it the same way as when the Mac changes.

## Add a setting

Add it to the table and to `SettingId`, and apply it in `apply`. A new kind of value also needs a case in `read_value` and `describe`.
