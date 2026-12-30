#include "messages.h"

#include "editor/text/allocate.h"

#include <string.h>

enum { HEADER_LIMIT = 4096, BODY_LIMIT = 256 * 1024 * 1024 };

void inbox_add(Inbox *inbox, const char *bytes, size_t length) {
    if (inbox->start > 0) {
        inbox->length -= inbox->start;
        memmove(inbox->bytes, inbox->bytes + inbox->start, inbox->length);
        inbox->start = 0;
    }

    if (inbox->length + length > inbox->capacity) {
        inbox->capacity = (inbox->length + length) * 2;
        inbox->bytes = reallocate(inbox->bytes, inbox->capacity);
    }

    memcpy(inbox->bytes + inbox->length, bytes, length);
    inbox->length += length;
}

static size_t header_size(const char *bytes, size_t length) {
    for (size_t i = 0; i + 4 <= length && i < HEADER_LIMIT; i++) {
        if (memcmp(bytes + i, "\r\n\r\n", 4) == 0) {
            return i + 4;
        }
    }

    return 0;
}

static bool names_length(const char *line, size_t size) {
    static const char name[] = "content-length:";

    if (size < sizeof name - 1) {
        return false;
    }

    for (size_t i = 0; i < sizeof name - 1; i++) {
        char letter = line[i] >= 'A' && line[i] <= 'Z' ? (char)(line[i] + ('a' - 'A')) : line[i];

        if (letter != name[i]) {
            return false;
        }
    }

    return true;
}

static bool read_length(const char *header, size_t size, size_t *length) {
    for (size_t line = 0; line < size;) {
        if (names_length(header + line, size - line)) {
            size_t i = line + sizeof "content-length:" - 1;
            size_t digits = 0;
            *length = 0;

            for (; header[i] == ' ' || header[i] == '\t'; i++) {
            }

            for (; header[i] >= '0' && header[i] <= '9' && *length <= BODY_LIMIT; i++) {
                *length = *length * 10 + (size_t)(header[i] - '0');
                digits++;
            }

            return digits > 0 && header[i] == '\r' && *length <= BODY_LIMIT;
        }

        line += (size_t)((const char *)memchr(header + line, '\n', size - line) - (header + line)) + 1;
    }

    return false;
}

InboxState inbox_next(Inbox *inbox, const char **body, size_t *length) {
    if (inbox->start == inbox->length) {
        return INBOX_WAITING;
    }

    const char *header = inbox->bytes + inbox->start;
    size_t available = inbox->length - inbox->start;
    size_t size = header_size(header, available);

    if (size == 0) {
        return available > HEADER_LIMIT ? INBOX_BROKEN : INBOX_WAITING;
    }

    if (!read_length(header, size, length)) {
        return INBOX_BROKEN;
    }

    if (available - size < *length) {
        return INBOX_WAITING;
    }

    *body = header + size;
    inbox->start += size + *length;

    return INBOX_MESSAGE;
}

char *inbox_take(Inbox *inbox) {
    Inbox rest = {0};
    char *bytes = inbox->bytes;
    inbox_add(&rest, bytes + inbox->start, inbox->length - inbox->start);
    *inbox = rest;

    return bytes;
}

void inbox_clear(Inbox *inbox) {
    free(inbox->bytes);
    *inbox = (Inbox){0};
}
