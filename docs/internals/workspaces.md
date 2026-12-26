---
title: Workspaces
description: What a workspace is, and how one opens.
---

# Workspaces

A workspace is a folder that Swan works in, and it has the name of that folder. Swan has one workspace open or none. `src/workspace.c` keeps it, and knows nothing about which files are open.

Choosing a folder opens it as the workspace: from the start view, with Open, or by starting Swan with it. It takes the place of the last one and of the open document, so Swan asks about unsaved changes first. The start view then stays until you choose a file.

Choosing a file to open begins in the workspace, and so does saving a new file. A file from elsewhere opens as usual and leaves the workspace open. Opening a file never opens a workspace by itself.

Swan doesn't remember the workspace after it quits.
