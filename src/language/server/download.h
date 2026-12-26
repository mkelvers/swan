#pragma once

#include "language/syntax/languages.h"

// The one on this computer, or else the one that Swan downloaded. Returns NULL if there is neither.
char *server_program(const Language *language);
// The error is NULL if the server can be used now.
typedef void (*DownloadAnswer)(const ServerSource *source, const char *error);
// Downloads it in the background, and never runs it.
void download_server(const ServerSource *source, DownloadAnswer done);
// Stays until the server is downloaded after all, also when Swan quits.
void decline_server(const ServerSource *source);
bool server_declined(const ServerSource *source);
