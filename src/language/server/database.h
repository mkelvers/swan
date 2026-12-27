#pragma once

#include "platform/platform.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *folder;
    char **words;
    size_t count;
} CompileCommand;
typedef struct {
    CompileCommand command; // Without words if there is none.
    bool mixed; // C or C++ is in it, and Objective-C too.
    bool own; // The command is that of the header itself.
} HeaderCommand;
// The compile_commands.json that clangd uses for the file, or NULL if there is none or Swan can't tell.
char *find_database(const char *path);
// Looks for the command of the header, or else of the file most like it. In a mixed one that file has its language.
HeaderCommand find_header_command(const char *database, const char *header, bool objc);
void free_compile_command(CompileCommand *command);
