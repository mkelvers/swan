---
title: Settings
description: How Swan reads the settings file, and how zooming changes it.
---

# Settings

Both you and Swan write `~/.swan/settings.toml`: you edit it, and zooming changes the text size in it. So Swan never writes the whole file from its own state. It only replaces the one value that changed.

## Descriptions

The limits of a setting matter to the code, the message about a wrong value, the comments in a new file and the JSON Schema for the [language server](language-servers.md#the-settings-file). Written by hand, those would soon disagree. So each setting is described once, in `resources/settings/`. The build makes the rest from that and puts it in `build/generated/`.

There is one file for each part of Swan, named after its folder in `src/`. `view.toml` becomes `generated/view_settings.h`, with a struct called `ViewSettings` and constants for the limits. A wrong name or type then doesn't compile. A part sees only its own struct, so it still works without the rest of Swan.

`src/settings/building/make_settings.c` does this, and stops the build if a description is wrong. It is a program of its own and never part of Swan.

`src/settings/settings.c` checks the file with the generated table and works without the rest of Swan. `src/settings/applying.c` connects it to the window, the tabs and the disk, and hands each part its struct. Neither names a setting, except the text size, as zooming writes that.

## Reading

Swan watches `~/.swan`, and makes it at start if it is missing, so a change applies no matter which program saved it. If `settings.toml` is a symlink, Swan also watches the folder of the file it leads to.

One mistake shouldn't hold back the rest of the file. A setting with a wrong value keeps the last one that worked, which is the default when Swan starts, and everything else applies. The red dot lists every wrong value and unknown name with its line. If the file isn't TOML, nothing in it applies, because Swan can't tell what it was meant to say. A missing file is not a problem: it means the defaults.

## Zooming

The window changes at once, but the file only once you stop zooming. The write runs in the background, so a slow disk never holds up the window. Only quitting right after zooming waits for it.

That write and a save of the same file in a tab must never cross, or one would undo the other. So whichever comes second waits. Swan also doesn't read the file while it writes it, because its own older size would replace a newer one in the window.

Swan finds the number through the parser, replaces it in the text, and parses the result before it writes. If the file isn't TOML, or has something else in place of the number, it stays untouched. The new size goes in once the file is right. If somebody else changes the size in the file meanwhile, theirs wins.

If the file is open in a tab, the tab gets the same edit. Its unsaved changes stay unsaved, and saving them later keeps the new size.

## Theme

`theme` sets the appearance of the whole app, not only Swan's own colours. The title bar, start view and dialogs follow it, and the editor hears about it the same way as when the Mac changes.

## Add a setting

Describe it in the file of the part that it belongs to:

```toml
[font_size]
about = "The size of the text."
number = [8, 40]
default = 13
```

`number` has the least and the most. `choices = ["system", "light", "dark"]` makes an `enum` instead. The build adds the limits and the default to what the user reads, so `about` leaves them out. No two files can have a setting with the same name, because the user's file doesn't say which part a setting is for.

Then use it where the struct arrives, such as `change_view`. The first setting of a part also needs a line in `apply`. A new kind of value needs a case in `make_settings.c` and in `read_value`.
