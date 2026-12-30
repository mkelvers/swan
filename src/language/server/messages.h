#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *bytes;
    size_t start;
    size_t length;
    size_t capacity;
} Inbox;
typedef enum {
    INBOX_WAITING,
    INBOX_MESSAGE,
    INBOX_BROKEN,
} InboxState;
void inbox_add(Inbox *inbox, const char *bytes, size_t length);
// The body stays valid until something is added.
InboxState inbox_next(Inbox *inbox, const char **body, size_t *length);
// Returns what the last message is in, and keeps only what comes after it.
char *inbox_take(Inbox *inbox);
void inbox_clear(Inbox *inbox);
