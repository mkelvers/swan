#pragma once

#include "language/syntax/languages.h"

typedef struct {
    char *version;
    char *url;
    char *checksum; // First a link to it for an extension. NULL for Go, which checks downloads itself.
} Release;
// Finds the newest one. It uses the internet, so call it in the background. Returns NULL if it is complete, or else an
// owned sentence that says why not.
char *find_release(const ServerSource *source, const char *temporary, Release *release);
void free_release(Release *release);
// A string is NULL where the site says nothing that can be used.
Release read_release(const ServerSource *source, const char *text, size_t length);
char *checksum_in(const char *list, const char *file);
char *replace_mark(const char *pattern, const char *mark, const char *text);
char *with_version(const char *pattern, const char *version);
