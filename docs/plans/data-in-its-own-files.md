---
title: Data in its own files
description: How settings, colours, keys, the shader and the swan leave the C files.
---

# Data in its own files

Some of what is in Swan's C files isn't C: a shader, a drawing, colours, keys and the descriptions of settings. No tool can check or format it there, and some of it exists twice. The limits of `font_size` are in the table, its comment and the schema, and the swan is in `icon.svg` and again as numbers in `start_view.m`.

So each of these gets a file of its own kind. All data is in `resources/`, with a folder for each kind, and none of it lies among the C files:

```
resources/
    icons/
    keys/mac.toml
    languages/languages.toml
    settings/view.toml, ...
    themes/dark.toml, light.toml
```

`languages/` and `src/view/icons/` move there too. C keeps what the program does.

## Settings

Each part of Swan has a file in `resources/settings/` that describes its settings and is named after its folder in `src/`. This is how `resources/settings/editor.toml` will look:

```toml
[tab_width]
about = "How many columns a tab takes."
whole = [1, 16]
default = 4
language = true
project = true
```

A small program in `tools/` reads all of these files during the build. It writes a typed struct for each part, the table that checks the user's file, the comments in a new file, and the JSON Schema. It stops the build if two parts use the same name, or if a default is outside its limits. What it writes goes in `build/` and not in Git, so it can't be out of date.

The code then reads plain C, and a wrong name or type doesn't compile:

```c
int width = editor->settings->tab_width;
```

Each part gets only its own struct. `src/editor` can have settings and still work without the rest of Swan. `src/settings` reads the user's files and hands out the structs, but names no setting itself, except the text size that zooming writes.

`language` and `project` say where else a setting may be given. Without them, only your own file counts.

### Reading the files

- Swan's defaults come first, then `~/.swan/settings.toml`, then `.swan/settings.toml` in the workspace. Within one file, `[language.<name>]` wins over the rest.
- A project can't choose programs or keys, because opening a folder must never run anything in it.
- A wrong value is reported with its line and keeps its last value. The rest of the file applies. If the file isn't TOML, nothing in it applies.
- `old_names` in the description keeps an old name working. Swan never rewrites a file because of it.

## Everything else

| What | Now | Then |
|---|---|---|
| The shader | A string in `renderer.m` | `src/platform/mac/shaders/shapes.metal`, as a shader is code for one system |
| The swan in the start view | Points in `start_view.m` | Read from `icon.svg`. How the wings move stays in code. |
| Colours | `theme.c`, and six more in `start_view.m` | `dark.toml` and `light.toml` in `resources/themes/` |
| Keys | A table in `keymap.c` | `resources/keys/mac.toml` |

These go into the app's resources, as the icons and languages do now. Swan still compiles the shader when it starts, because Apple's command line tools have no Metal compiler. Compiling it during the build would need all of Xcode.

Colours and keys use the format that a user would write, so themes and `[keys]` of your own can come later without a second reader.

## What stays in C

- Messages and menus. Swan has one language, and a message is easiest to get right beside the code that shows it.
- Short tables that belong to an `enum`, such as the names of the kinds in `rules.c`.
- `unicode_tables.h`. A program writes it from Unicode's own files, and it has to be fast. That program isn't a test, so it moves from `tests/` to `tools/`.

## Order

Each step is a pull request that works without the next one.

1. The shader.
2. The swan.
3. The colours.
4. `tools/` and the settings that exist now, with the generated schema.
5. A wrong value no longer holds back the rest, and mistakes have a line number.
6. The keys. Commands need names for this, and those names may not change afterwards.
7. `languages/` and the icons move into `resources/`.

Settings for languages and projects come with the first setting that needs them. `languages.toml` keeps working, and its contents can move into `settings.toml` later.

Reading the colours and keys adds work at startup, so steps 3 and 6 compare `just bench` before and after.
