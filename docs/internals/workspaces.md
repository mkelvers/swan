---
title: Workspaces and tabs
description: What is on screen when, and how workspaces, open files and closing work.
---

# Workspaces and tabs

## What is on screen

| Workspace | Open files | Swan shows |
| --- | --- | --- |
| none | none | the start view, with the swan |
| open | none | the sidebar and the empty editor |
| none | some | the current file |
| open | some | the sidebar and the current file |

The title bar has the name of the workspace, or of the current file if none is open. It has a shade of its own, except above the start view.

The start view is the first page. It shows only when there is nothing else to show, whether Swan has just started or everything was closed. `update_start` in `src/documents/starting.c` is the only place that decides this.

## Workspaces

A workspace is a folder, and has its name. Swan has one open or none. `src/workspace.c` keeps it, and knows nothing about which files are open.

Choosing a folder opens it, and so does starting Swan with one. That closes every tab, also if it is the same folder again. It opens no file by itself. A workspace stays open until you run `workspace: close`, open another folder, or close the window. Closing the last file doesn't close it, and Swan doesn't remember it afterwards.

Choosing a file to open begins in the workspace, and so does saving a new file. A file from elsewhere leaves the workspace open.

## Tabs

Every open file is a tab, with or without a workspace. `src/documents/tabs.c` has the list. The text, view and colours of the current tab are in `app.left`, where the rest of Swan works with them. They move into its `Tab` when another one becomes current, so use `side_of` to reach any tab.

A tab can also hold the places where a name is used, instead of a file. `current_references` in `tabs.c` tells, and then `app.left.path` is `NULL`. See [language-servers.md](language-servers.md#uses-in-all-files).

While a file is open, a bar above the text shows the tabs. `src/documents/choosing.c` handles it and `src/view/tab_bar.c` draws it. Clicking a tab goes to it, and the × that shows under the mouse closes it. When the tabs don’t fit, the bar scrolls sideways.

Dragging a tab sideways moves it to another place. The list in `tabs.c` keeps its order until the mouse button goes up. Until then `choosing.c` only draws the tab at the mouse, with a gap at the place where it would go. Escape, going to another tab, opening the command panel or leaving the window for another app puts it back.

⌘1 to ⌘9 go to a tab by its place in the list. ⌘W closes the current one, or the window when there is none. A file that changed on disk is read again when its tab becomes current, unless it has unsaved changes.

One language server runs at a time, for the current tab. If that tab needs none, the last one stays for the other tabs. `workspace: reload` starts it again only from a file that uses it. See [language-servers.md](language-servers.md).

## Sidebar

The sidebar shows the files of the workspace, left of the tab bar and the text. `src/sidebar/tree.c` has the list and `src/sidebar/sidebar.c` the rest, such as the mouse, scrolling and the width. `src/view/file_list.c` draws it.

Folders come first, then files, each by name without regard to case. Folders and files have the same color, and only the current file and the row under the mouse are brighter. A folder is read when it is opened, and closing it forgets which folders in it were open. `is_hidden` in `tree.c` has the files that never show.

An arrow shows whether a folder is open. Files have an icon from [Material Icon Theme](https://github.com/material-extensions/vscode-material-icon-theme). `file_icon` in `src/view/file_icons.c` finds it by the whole name, then by the longest ending, and then again without the last part of the name. A file that it doesn't know gets a blank page.

Swan draws the icons without their colors. The main shade of an icon gets the color of the file's name, and its other shades are fainter. `remove_color` in `characters.m` does that. `draw_file_row` then makes the whole icon fainter than the name, as solid shapes look bolder than text. Arrows are as strong as the names.

The icons are the theme's own SVG files, in the app's resources. `just app` fetches the version that the `justfile` names, once, and Swan itself downloads nothing. The theme's `material-icons.json` says which file gets which icon. `src/view/icons/` has what Swan adds: the arrows, and `more.json` for files that the theme has no icon for. To update the theme, change its version and hash in the `justfile`.

Clicking a file opens it with `app_open`, unless it is gone or became a folder since it was listed. The row of the current file is found by its path, or else by the file itself, as a link or another way to write an accent gives the same file another path.

The list is read again after every save, when Swan becomes active, and when another program changes something in the workspace or in an open folder. That reads the workspace and all open folders on the main thread. Opening a workspace starts a fresh list.

`platform_watch` tells which folder changed, but not which file, so also a changed `.gitignore` only means that its folder is read again. Changes that keep coming are read once a second. Swan leaves out what happens in closed folders and in `.git`, except for `.git/info`, as Git writes there often without changing the list. These show only after the next save or when Swan becomes active:

- Changes in an open folder that is behind a link.
- Rules outside the workspace, such as the user's global file or those of a bigger repository around it.
- A file that Git starts or stops tracking.

Files and folders that Git ignores are grey, also under the mouse and as the current file. `find_ignored` in `src/sidebar/ignored.c` asks `git check-ignore` in the background each time the rows change or are read again. Until it answers, rows keep the color they had, and those of a folder that was just opened get the color of that folder. An answer for rows that have changed since is left out, and Git is asked again.

- Git gives up on the whole list if one path is behind a link or in a submodule. So rows are asked about together only if they belong to the same repository, from inside the link or the repository that they are in.
- Each repository follows its own rules, but everything inside an ignored folder is ignored, except for files that the repository around it tracks.
- Git first gets all rows, with `--no-index`, and then the ones that a rule matches, to leave out tracked files. Comparing a path with the tracked files is slow in a large repository.
- `core.fsmonitor` is off, as it lets a repository choose a program that Git runs.
- `git check-ignore` reads a name such as `[a].c` as a pattern when it looks for tracked files. If that pattern also matches a tracked `a.c`, the ignored file isn't grey.

Without Git or a repository nothing is grey. The `git` that comes with macOS opens a dialog if the developer tools are missing, so `platform_has_program` checks for those first.

The width isn't stored on disk. A narrow window shows less of the sidebar, and `app.left.x` is where it ends. Everything that is drawn or clicked on the left side has to count from there.

## Unsaved changes

`src/documents/closing.c` handles everything that closes files: a tab, the workspace or the window. It asks once about all the files that would lose something. After Save All it waits for the files to be written and then goes on. If one can't be saved, or you cancel its save dialog, everything stays open.

Each tab with unsaved changes has a recovery file of its own. After a crash, Swan offers all of them in one question.
