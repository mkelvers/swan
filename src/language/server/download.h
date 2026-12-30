#pragma once

#include "language/syntax/languages.h"

typedef struct {
    char *program;
    char *script; // NULL if the program is the server itself.
    char *folder; // NULL if Swan didn't download it.
} ServerCommand;
bool server_command(const Language *language, ServerCommand *command);
bool server_command_of(const Language *language, const char *version, ServerCommand *command);
void free_command(ServerCommand *command);
bool server_is_own(const Language *language);
ServerSource node_source(void);
bool is_downloaded(const ServerSource *source);
// NULL if it isn't there.
char *downloaded_program(const ServerSource *source);
// The version is new, and NULL if there is none or if it failed, which the error says.
typedef void (*DownloadAnswer)(const ServerSource *source, const char *version, const char *error);
// Works in the background. The new version isn't used before accept_version.
void download_server(const ServerSource *source, DownloadAnswer done);
// Keeps the one before it, as another Swan may still be running that.
void accept_version(const ServerSource *source, const char *version);
void reject_version(const ServerSource *source, const char *version);
bool servers_need_check(void);
void servers_checked(void);
