#pragma once

#include "language/syntax/languages.h"

typedef struct {
    char *version;
    char *url;
    char *checksum; // Of an extension, first the link to it. Go keeps its own, so there it is NULL.
} Release;
// Finds the newest one. It uses the internet, so call it in the background. Returns false if it isn't complete.
bool find_release(const ServerSource *source, const char *temporary, Release *release);
void free_release(Release *release);
// What a site says about its newest one. The strings are NULL where it says nothing that can be used.
Release read_release(const ServerSource *source, const char *text, size_t length);
// The checksum of a file in a list of them, or NULL.
char *checksum_in(const char *list, const char *file);
// Puts the text everywhere that the pattern has the mark.
char *replace_mark(const char *pattern, const char *mark, const char *text);
// The same for {version}. It leaves the mark if the version is NULL.
char *with_version(const char *pattern, const char *version);
bool fetch(const char *url, const char *file);
