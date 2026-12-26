#pragma once

// The folder that Swan works in. It stays open when a file from elsewhere is opened.
void open_workspace(const char *folder);
// NULL if none is open.
const char *workspace_folder(void);
void stop_workspace(void);
