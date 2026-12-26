---
title: Workspaces and tabs
description: The original plan for workspaces, several open files, and the start view.
status: built
---

# Workspaces and tabs

## Decided

**The swan is the first page.** It shows only when Swan has nothing else to show: no workspace and no open file. That is why you see it when you start Swan without a file or a folder, and again once you have closed everything.

**A workspace is a folder**, and has its name.

- Opening one opens no file by itself. A workspace without open files shows the empty editor, and later the sidebar.
- Closing the last file leaves you in the workspace.
- It ends when you close it from the command panel, open another folder, or close the window.
- Swan doesn't remember it, or the files that were open in it.

**Every open file is a tab.** Files from outside the workspace, and files without any workspace, are tabs like all others. A tab shows the name of its file and nothing more.

- Opening a file that is already open goes to its tab.
- Each tab keeps its text, undo, cursor, scroll position and unsaved changes.
- ⌘W closes the tab, or the window when there is none.
- Opening a workspace closes every tab, also when it is the same one.

**Unsaved changes are asked about once**, for all the files at once: Save All, Don’t Save or Cancel. If a file can't be saved, everything stays open.

**The sidebar is only there in a workspace.** It shows the workspace's files and folders.

## Steps

1. The workspace.
2. Several open files, the empty workspace, and closing a workspace.
3. The bar that shows the tabs.
4. The sidebar.

## Cost in a year

Much of Swan is about one document, and that stays so: the current tab is on the left side, and the others wait in a list. Taking several files out again would be hard, but the bar and the sidebar both need them.

## Changes

- 2026-12-26: ⌘1 to ⌘9 go to a tab by its place.
- 2026-12-26: An × shows on the tab under the mouse, and closes it.
- 2026-12-26: The sidebar leaves out the version control and system files that Zed hides by default. Its edge can be dragged, and Swan forgets the width when it quits.
- 2026-12-26: The name of the workspace is in the title bar, also while a file is open, and not in the sidebar.
- 2026-12-26: Folders and files are told apart by the brightness of their names, as rows have no icons.
- 2026-12-26: Rows have icons after all: an arrow for a folder, and an icon from Seti in one color for a file.
- 2026-12-26: Folders and files have the same color, between that of the text and the muted one.
- 2026-12-26: The icons are from File Icons instead of Seti, as it knows many more languages.
- 2026-12-26: The icons are from Material Icon Theme instead, without their colors, and folders only have arrows.
- 2026-12-26: The icons of files are smaller and fainter than the names, as they looked too bold.
- 2026-12-26: The icons are SVG files in the app's resources, not part of the code.
