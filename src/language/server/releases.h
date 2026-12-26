#pragma once

#include "language/syntax/languages.h"

typedef struct {
    char *version;
    char *url;
    char *checksum; // Of an extension, first the link to it.
} Release;
// Finds the newest one. It uses the internet, so call it in the background. Returns false if it isn't complete.
bool find_release(const ServerSource *source, const char *temporary, Release *release);
void free_release(Release *release);
// What a site says about its newest one. The strings are NULL where it says nothing that can be used.
Release read_release(const ServerSource *source, const char *text, size_t length);
// The checksum of a file in a list of them, or NULL.
char *checksum_in(const char *list, const char *file);
// Puts the version where the pattern has {version}.
char *with_version(const char *pattern, const char *version);
bool fetch(const char *url, const char *file);
