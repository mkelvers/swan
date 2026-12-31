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

Opening a workspace closes every tab, even if it is the same folder again. So if files and folders are opened together, Swan opens the files and leaves the folders out. Closing the last tab leaves the workspace open. Swan doesn't remember either one after it quits.

## Tabs

Most of Swan works on one document, `app.left`. The current tab's text, view and colours are there, not in its `Tab`. Switching tabs moves them back into the old `Tab` and takes out the new one's. Use `side_of` to reach any tab without caring which one is current.

A tab can also show a list instead of a file: the uses of a name, or what changed. `src/documents/listing.c` puts one together from lines of several files, and knows which line of which file each one leads to. `current_listing` returns it, and `app.left.path` is then `NULL`.

### Changes by other programs

An open file shows what another program writes to it right away, if you have no unsaved changes in it. Swan makes that an edit of its text instead of opening the file again. So the colours don't flicker, undo can bring the old text back, and what you were looking at stays in place. New lines follow the indentation and line endings that the text has now, and undo brings the old ones back with it. Only the current tab does this. The others look at their files when they come back.

This follows the watcher of the workspace. A file outside it is only looked at when Swan becomes active.

## Sidebar

The sidebar has to match the disk without reading a whole project. It reads only the workspace folder and the folders you have open in it. It reads them again when they change on disk, after a save, and when Swan becomes active.

Reading and sorting them again happens in the background, because a folder can have tens of thousands of files and an agent can change it all the time. The window only takes over the rows. If you open, close or rename something in the sidebar meanwhile, the result no longer fits, and it reads them once more.

What you do to files in the sidebar itself, apart from copying, has to show at once, because some of the rows are selected right after. So Swan changes only the rows that it is about, and then reads the folders in the background as well. That finds what the rows alone can't tell, such as what a failed deletion has left behind.

### Colours from Git

You open Swan to see what changed, often while another program is still changing it. So each file has the colour of what happened to it since the last commit, and a folder has the colour of what is in it, even while it is closed. Staging makes no difference.

`src/sidebar/tracking.c` asks `git status` for that, and `git check-ignore` which files to grey out. Both run in the background, so rows keep their colour until the answer comes. Symlinked folders and nested repositories are asked about separately, because Git rejects the whole list if one path is outside its repository.

A repository can name programs in its own settings that `git status` then runs. Swan turns those off, as opening a folder must never run anything in it. If one can't be turned off, the files get no colours. It doesn't look inside submodules from outside for the same reason. Programs from your own settings, such as Git LFS, do run.

Swan asks again after any change in the workspace, except in an ignored folder. A commit only changes Git's own folder, which can be somewhere else, as in a worktree. Swan watches that one too. It waits longer between questions if Git is slow to answer.

With a split index, Git gives the shared part a new time whenever it reads the index, also for Swan. The system reports that as a change to Git's folder, so each look would start the next one. For such a repository, `src/git/folder.c` compares the names, sizes and times of what is directly in that folder, without the shared part, and Swan only looks again if they differ. Every real change shows there: a new shared part also needs a new index, and Git makes a lock beside a file before it writes it, which gives the folder itself a new time.

The watcher doesn't see everything. Changes behind a symlink or in your global ignore file only show after a save or when Swan becomes active.

### Changed lines

The bars beside the line numbers show what changed in the current file, before you save it. Git can't see text that isn't saved, so it only gives Swan the file from the last commit, and `src/git/lines.c` compares the two. That happens in the background after each change, and the old bars stay until the new ones are there. Drawing asks for them, so no other code has to say that the text or the tab changed.

The comparison first pairs the lines that both texts have exactly once, and only looks for the fewest changes between those. That is fast for long files, and keeps a new function in one piece. A file that the last commit doesn't have gets no bars, as every line would have one. Neither does one above 16 MB.

Git can also have another text than the disk: a pointer for a file in Git LFS, or one that `ident` or `working-tree-encoding` changes. Only a filter can turn the first back into the file, and Swan runs none for this, as the repository can choose which. The old lines would be wrong, and restoring them would break the file. So `src/git/conversions.c` asks Git which files have such an attribute, and those get no bars.

A line that only ends differently has changed too, and so has the last one when its break comes or goes. But Git can be set to turn each “\r\n” on the disk into “\n”, and then a file can have other endings everywhere without a change. Swan does the same to the text before it compares it, so that the bars show what `git diff` would. Git has no command that says what it would make of a text that isn't saved, so `src/git/endings.c` repeats its rule. With `text=auto` or `core.autocrlf` Git leaves a file alone if it looks binary, or if it already has it with “\r\n”. What counts for that is what was added for the next commit, not the last commit. While a file has a conflict, it is the text of the current branch, and nothing if that branch deleted the file.

If a file is marked as `text` but was committed with “\r\n”, all of its lines have bars, as the next commit would change them all. `git status` may only say so once the file has been written again.

A click on a bar shows the old lines above the new ones. They aren't part of the text, so the cursor, searching and saving know nothing about them. Instead, the view has a gap of some rows above a line. Anything that turns a line into a place in the window, or back, has to go through `src/view/layout.c`, which skips the gap.

The open change follows the text by its lines in the old version, because typing doesn't move those. After a commit it goes by the new ones instead. If the change is gone, it closes. It belongs to its tab, so it is still open when you come back to the tab, and closes with it.

“Restore” beside the open change puts its old lines back, and “git: restore” does it for every change that the selection touches. Swan compares the texts again first, as the bars can be a few keys behind and the wrong lines would be replaced. Each line gets the bytes that it had, with its line ending. Only in a file with “\r\n” that Git converts does it get that ending again, which Git doesn't count as a change. It is an edit like any other, so undo brings the changes back.

### The list of changes

An agent can change many files at once, and commit them before you look. So “git: show changes” lists all changes since the last commit, and “git: compare to main” those since the branch left the main one, whether they are committed or not. The main branch is the one that `origin` says it is, or else one called `main` or `master`.

Git only says which files differ, and gives Swan their old text. `src/git/lines.c` compares the lines, so the list matches the bars, and has what you haven't saved. A file that is only different in a tab, and not on disk, isn't in the list.

While Git compares files, it can write what it learned about them to its index. It locks the index for that, so an agent that commits at that moment fails. It also runs hooks, which the repository can choose. So each time Git gets a copy of the index in a temporary folder, with a lock already beside it. Git then can't write at all, and gives the same answer. The price is that it reads files with only a new time again each time, until someone else's Git updates the real index. Few files have that, and the colours in the sidebar cost the same. The copy is written in full. The system would report a clone as a change to the index itself, and as Swan watches its folder, each look would start the next one.

If the index is sparse, Git can also add objects when it only reads it, and no setting stops that in every case. So `git_ask_index` gives it an empty folder that nobody can write to as the place for new objects, and tells it where the real ones are. Starting Git takes longer than most of its answers, so `git_open` finds those, the index and the path in the repository with one command.

Git can lack the old text of a file, as in a partial clone, and Swan never lets it use the network to get one. `git diff` then fails as a whole, because it reads the old text of each file with a new time to see whether it is the same. So when it fails, Swan asks again with `diff.autoRefreshIndex=false`, which needs no texts but also lists the files that are the same. Those go away with two more questions: what differs between the commit and the index, and between the index and the disk. Neither needs the old texts. While one is missing, a file can still be in the list without a change: if its content was staged or committed and then changed back, if it has a conflict and was changed back, or if it was only saved with other line endings. A commit whose folders are missing, as in a clone with `--filter=tree:0`, gives no list. Hashing the files with `git hash-object` would be wrong for some, because it doesn't look in the index and so changes line endings that Git would leave alone.

All of it is put together in the background. It is asked for again whenever the bars are, but only while the list is in sight, and at most a third of the time goes to Git. A new list keeps the place you were at and the colours it had. Links, binary files, those above 16 MB, and those that get no bars because Git has another text of them or none, have only their name in it. So do the last ones once all texts together reach 64 MB.

### Changing files

Making, renaming, moving, copying and deleting files all go through `src/sidebar/changing.c`, whether they come from the menu, the keys or a drag. What has to hold is that no file is lost by accident: nothing replaces another file, and only Delete removes one for good, after a question.

Delete can't be undone. Git has what was committed, and anything else is gone. It runs in the background, because a large folder takes long.

You can go on working meanwhile, so at its end a deletion only closes the tabs that you agreed to lose: those that still have the same path, and no newer text than when Swan asked. A tab with newer text stays open without a file, and saving it makes the file again.

Each change is a path before and a path after, where a file that was made has nothing before it. Undo goes from after to before, and redo the other way, so neither needs code for each kind of change. Undoing a new file or a copy moves it to the Trash, where redo gets it back. Undo is only for the open workspace, and drops a change that it can't take back, so that the ones before it can still be undone.

The open tabs follow a file that moves, with their unsaved changes. Two tabs never have the same path, because they would save over each other. That can happen when the file of a tab was deleted and another one moves there. Only the disk knows whether two names are the same to it, so after a move Swan looks whether a tab without a file has one now, and moves it back if so. A save writes to the path that the tab had when it began, so a change waits until its files have been saved. A save to a file that is being deleted waits as well, and then brings the file back, because the last thing that you asked for has to win. If its folder is gone as well, the save fails and the tab keeps its text. A move waits for a save to its new path too, which would otherwise replace the file, and for the deletion of the folder that it goes into. A move or deletion of something that is still being copied, or of the folder that a copy goes into, waits for the copy, which would otherwise miss a part of it, and the question before the deletion waits as well. A copy into a folder that is being deleted starts when that is done, and then says that the folder is gone. Copying can take long and runs in the background. A copy only gets its name once it is complete, so two copies at once never take the same one.

Swan only quits once everything that it copies or deletes is done, because a part of it would be worse than either. Closing a tab in the meantime doesn't take back the quit, but opening or closing a workspace does. Closing the workspace doesn't stop that work, but waits for a change that itself waits, even if that is for a long copy. Undo does nothing in the meantime, because it would take back an older change than the one you see.

Thousands of files at once must not hold up the window. The disk is asked where each folder and tab really is, but not for every file, and the rows of copies come with the next refresh. Whether two changes have to wait for each other is found by looking up paths in a sorted list, without regard to case, because comparing thousands with thousands takes too long. Moves, undo and redo still happen file by file on the main thread, because the tabs have to follow each one.

The sidebar either has the keyboard or it doesn't, and rows are only selected while it does. Undo, copy and paste work on files then, and on text otherwise.

Its width is kept in characters, not points, so the same names fit at every text size. A narrow window shows less of it without changing that width, and it comes back when there is room again.

The icons are SVG files from [Material Icon Theme](https://github.com/material-extensions/vscode-material-icon-theme), drawn without their colours. To update them, change the version and hash in the `justfile`. Icons that the theme doesn't have go in `resources/icons/`.

## Unsaved changes

Closing a tab, the workspace or the window all goes through `src/documents/closing.c`, and waits by one rule: no question may be open, and nothing that it is about may still be on its way to the disk. For a tab that is its save, for the workspace every save and every change that still waits, and for quitting also every copy and deletion.

The same rule holds the other way round. While any question is open, nothing that ends in the background takes effect: the end of a save, a copy or a deletion waits for the answer. Otherwise it could close or change the tab that the question is about, and a “Save” would find nothing to save.

When nothing is in the way, it asks once about every file that would lose changes. “Don’t Save” throws the text away in the same step in which it closes. If Swan asked earlier, something could still stop the closing, and the tab would stay open with a text that already counts as given up. If a file can't be saved, or you cancel, everything stays open.

Swan also writes each tab with unsaved changes to its own recovery file, and offers them all after a crash.

A save writes a new file and puts it in the place of the old one, so the file is always whole, even if the Mac loses power. A file with several names, called hard links, would lose the link that way, and its other names would keep the old text. VS Code, Zed, Vim, Neovim and Sublime Text all keep the link by default, so Swan writes into such a file instead. That can stop in the middle. So the save first writes a copy of its text in the format of a recovery file, and waits until the disk has it. After a crash, Swan offers it as usual, and says that the file may be damaged. The copy isn't the recovery file of the tab, because typing and undo change or delete that one while the save still runs. If the write stops in the middle, nothing in the tab counts as saved any more, and the copy becomes its recovery file, so there is never an older text beside a newer one. If the copy can't be made, the file is replaced like any other and loses its link, because its text matters more.
