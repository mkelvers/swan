---
title: Workspaces and tabs
description: How the workspace, tabs, sidebar and unsaved changes fit together.
---

# Workspaces and tabs

You can open a folder, single files, or both, so Swan keeps the two apart. A workspace is just a folder, and `src/workspace.c` knows nothing about open files. Every open file is a tab, even if it isn't in the workspace.

| Workspace | Open files | Swan shows |
| --- | --- | --- |
| none | none | the start view |
| open | none | the sidebar and an empty editor |
| none | some | the current file |
| open | some | the sidebar and the current file |

Opening a workspace closes every tab, even if it is the same folder again. Closing the last tab leaves the workspace open. Swan doesn't remember either one after it quits.

## Tabs

Most of Swan works on one document, `app.left`. The current tab's text, view and colours are there, not in its `Tab`. Switching tabs moves them back into the old `Tab` and takes out the new one's. Use `side_of` to reach any tab without caring which one is current.

A tab can also show the uses of a name instead of a file. `current_references` returns them, and `app.left.path` is then `NULL`.

## Sidebar

The sidebar has to match the disk without reading a whole project. It reads only the workspace folder and the folders you have open in it. It reads them again when they change on disk, after a save, and when Swan becomes active.

Swan asks `git check-ignore` which files to grey out, instead of reading `.gitignore` itself. That runs in the background, so rows keep their colour until the answer comes. Symlinked folders and nested repositories are asked about separately, because Git rejects the whole list if one path is outside its repository.

The watcher doesn't see everything. Changes behind a symlink, in your global ignore file, or in which files Git tracks only show after a save or when Swan becomes active.

Its width is kept in characters, not points, so the same names fit at every text size. A narrow window shows less of it without changing that width, and it comes back when there is room again.

The icons are SVG files from [Material Icon Theme](https://github.com/material-extensions/vscode-material-icon-theme), drawn without their colours. To update them, change the version and hash in the `justfile`. Icons that the theme doesn't have go in `src/view/icons/`.

## Unsaved changes

Closing a tab, the workspace or the window all goes through `src/documents/closing.c`. It asks once about every file that would lose changes. If a file can't be saved, or you cancel, everything stays open.

Swan also writes each tab with unsaved changes to its own recovery file, and offers them all after a crash.
