---
title: Themes
description: How to make a theme, and how Swan picks, previews and reloads them.
---

# Themes

A theme has to fit both a dark and a light Mac, but many people only want one of the two. So a theme is one file with a dark part, a light part or both, and Swan fills in what it leaves out.

## Make one

Put a file with any name that ends in `.toml` in `~/.swan/themes`:

```toml
name = "Nord"

[dark]
window.background = "#2E3440"
code.keyword = "#81A1C1"

[light]
window.background = "#ECEFF4"
code.keyword = "#5E81AC"
```

`name` is what the command panel lists and what `theme` in `settings.toml` has to say. [`swan.toml`](../../resources/themes/swan.toml), Swan's own theme, has every colour that there is, so it is the best one to copy. A colour can have two more digits for its opacity.

Colours that are missing come from the same part of Swan's own theme. A theme therefore still works when a newer Swan has more of them. Only `swan.toml` has to be complete, and Swan doesn't start without it.

## Choosing

There are two settings, because they answer different questions: `theme` is the name, and `appearance` says whether you want its dark or its light part, or the one that fits the Mac. A theme with one part always shows that part. `appearance` stays as it is then, for the next theme that has both.

The appearance is that of the whole app, not only of Swan's own drawing. The title bar, start view and dialogs follow it, and the editor hears about it the same way as when the Mac changes.

`theme: choose` in the command panel shows each theme while its row is selected. That never touches the settings, so closing the panel only has to end the preview.

## Changes

`src/settings/theming.c` reads the themes with the watch that Swan has on `~/.swan` anyway. You see your colours change when you save the file. Themes behind a symlink are only read again when you save them in Swan or come back to its window, because the system doesn't report changes there.

A mistake in a file leaves the theme as it was, and the red dot says what is wrong. If the theme isn't there at all, or was wrong from the start, Swan uses its own until that is fixed and keeps your setting. Two files with the same name are both left out, because Swan can't know which one you mean.
