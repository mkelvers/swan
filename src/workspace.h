#pragma once

// The workspace stays open when a file from elsewhere is opened.
void open_workspace(const char *folder);
// NULL if none is open. Valid until another one is opened.
const char *workspace_folder(void);
void stop_workspace(void);
