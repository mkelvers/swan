---
title: Workspaces and tabs
description: What is on screen when, and how workspaces, open files and closing work.
---

# Workspaces and tabs

## What is on screen

| Workspace | Open files | Swan shows |
| --- | --- | --- |
| none | none | the start view, with the swan |
| open | none | the empty editor, with the name of the workspace |
| either | some | the current file |

The start view is the first page. It shows only when there is nothing else to show, whether Swan has just started or everything was closed. `update_start` in `src/documents/starting.c` is the only place that decides this.

## Workspaces

A workspace is a folder, and has its name. Swan has one open or none. `src/workspace.c` keeps it, and knows nothing about which files are open.

Choosing a folder opens it, and so does starting Swan with one. That closes every tab, also if it is the same folder again. It opens no file by itself. A workspace stays open until you run `workspace: close`, open another folder, or close the window. Closing the last file doesn't close it, and Swan doesn't remember it afterwards.

Choosing a file to open begins in the workspace, and so does saving a new file. A file from elsewhere leaves the workspace open.

## Tabs

Every open file is a tab, with or without a workspace. `src/documents/tabs.c` has the list. The text, view and colours of the current tab are in `app.left`, where the rest of Swan works with them. They move into its `Tab` when another one becomes current, so use `side_of` to reach any tab.

While a file is open, a bar above the text shows the tabs. `src/documents/choosing.c` handles it and `src/view/tab_bar.c` draws it. Clicking a tab goes to it, and the × that shows under the mouse closes it. When the tabs don’t fit, the bar scrolls sideways.

⌘1 to ⌘9 go to a tab by its place in the list. ⌘W closes the current one, or the window when there is none. A file that changed on disk is read again when its tab becomes current, unless it has unsaved changes.

One language server runs at a time, for the current tab. If that tab needs none, the last one stays for the other tabs and the right side. `workspace: reload` starts it again only from a file that uses it. See [language-servers.md](language-servers.md).

## Unsaved changes

`src/documents/closing.c` handles everything that closes files: a tab, the workspace or the window. It asks once about all the files that would lose something. After Save All it waits for the files to be written and then goes on. If one can't be saved, or you cancel its save dialog, everything stays open.

Each tab with unsaved changes has a recovery file of its own. After a crash, Swan offers all of them in one question.
