#pragma once

#include "language/syntax/languages.h"

typedef struct {
    char *program;
    char *script; // What the program runs, or NULL.
} ServerCommand;
// The one on this computer, or else the one that Swan downloaded. Returns false if there is neither.
bool server_command(const Language *language, ServerCommand *command);
void free_command(ServerCommand *command);
bool server_needs_node(const ServerSource *source);
// The error is NULL if the server can be used now.
typedef void (*DownloadAnswer)(const ServerSource *source, const char *error);
// Downloads it in the background after those before it, and never runs it.
void download_server(const ServerSource *source, DownloadAnswer done);
// Stays until the server is downloaded after all, also when Swan quits.
void decline_server(const ServerSource *source);
bool server_declined(const ServerSource *source);
