#pragma once

#include "language/syntax/languages.h"

typedef struct {
    char *program;
    char *script; // What the program runs, or NULL if it is the server itself.
    char *folder; // Of the download, or NULL if Swan didn't download it.
} ServerCommand;
// Finds the server on this computer, or else the one that Swan downloaded. Returns false if there is neither.
bool server_command(const Language *language, ServerCommand *command);
// The same for a version that was only just downloaded.
bool server_command_of(const Language *language, const char *version, ServerCommand *command);
void free_command(ServerCommand *command);
bool server_is_own(const Language *language);
// What runs those that need it.
ServerSource node_source(void);
bool is_downloaded(const ServerSource *source);
// Returns NULL if it isn't there.
char *downloaded_program(const ServerSource *source);
// The version is new, and NULL if there is none or if it failed, which the error says.
typedef void (*DownloadAnswer)(const ServerSource *source, const char *version, const char *error);
// Gets the newest version in the background. It isn't used before accept_version.
void download_server(const ServerSource *source, DownloadAnswer done);
// Keeps the one before it, as another Swan may still be running that.
void accept_version(const ServerSource *source, const char *version);
void reject_version(const ServerSource *source, const char *version);
// Whether a day has passed since the last call of servers_checked.
bool servers_need_check(void);
void servers_checked(void);
