#pragma once

// The folder that Swan works in. It stays open when a file from elsewhere is opened.
void open_workspace(const char *folder);
// Each is NULL if no workspace is open.
const char *workspace_folder(void);
const char *workspace_name(void);
void stop_workspace(void);
