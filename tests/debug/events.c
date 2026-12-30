#include "events.h"

#include "editor/text/allocate.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

_Thread_local Site seen_site;
_Thread_local uint64_t cause;

static struct {
    pthread_mutex_t lock;
    int file;
    uint64_t number;
    bool only_timing;
    double began;
} events = {.lock = PTHREAD_MUTEX_INITIALIZER, .file = -1};

double now_ms(void) {
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6;
}

static void add(Json *json, const char *bytes, size_t length) {
    if (json->length + length > json->capacity) {
        json->capacity = (json->length + length) * 2;
        json->bytes = reallocate(json->bytes, json->capacity);
    }

    memcpy(json->bytes + json->length, bytes, length);
    json->length += length;
}

// Swan's own decoder isn't used, because a mistake in it has to show here.
static size_t valid_character(const char *text, size_t length) {
    unsigned char first = (unsigned char)text[0];
    size_t size = first < 0x80 ? 1 : first >= 0xC2 && first < 0xE0 ? 2 : first >= 0xE0 && first < 0xF0 ? 3 : 4;
    unsigned char second = length > 1 ? (unsigned char)text[1] : 0;

    if (size == 1) {
        return 1;
    }

    if (first < 0xC2 || first > 0xF4 || size > length || (first == 0xE0 && second < 0xA0) ||
        (first == 0xED && second > 0x9F) || (first == 0xF0 && second < 0x90) || (first == 0xF4 && second > 0x8F)) {
        return 0;
    }

    for (size_t i = 1; i < size; i++) {
        if (((unsigned char)text[i] & 0xC0) != 0x80) {
            return 0;
        }
    }

    return size;
}

static void add_string(Json *json, const char *text, size_t length) {
    add(json, "\"", 1);

    for (size_t i = 0; i < length;) {
        size_t size = valid_character(text + i, length - i);
        unsigned char character = (unsigned char)text[i];
        char escaped[8];

        if (character == '"' || character == '\\') {
            add(json, escaped, (size_t)snprintf(escaped, sizeof escaped, "\\%c", character));
        } else if (character < 0x20 || character == 0x7F) {
            add(json, escaped, (size_t)snprintf(escaped, sizeof escaped, "\\u%04x", character));
        } else if (size == 0) {
            add(json, "\\ufffd", 6);
            size = 1;
        } else {
            add(json, text + i, size);
        }

        i += size;
    }

    add(json, "\"", 1);
}

static void add_name(Json *json, const char *name) {
    if (name) {
        add_string(json, name, strlen(name));
        add(json, ":", 1);
    }
}

void json_raw(Json *json, const char *name, const char *value, size_t length) {
    add_name(json, name);
    add(json, value, length);
    add(json, ",", 1);
}

void json_open(Json *json, const char *name, char bracket) {
    add_name(json, name);
    add(json, &bracket, 1);
}

void json_close(Json *json, char bracket) {
    if (json->bytes[json->length - 1] == ',') {
        json->length--;
    }

    add(json, &bracket, 1);
    add(json, ",", 1);
}

void json_bytes(Json *json, const char *name, const char *bytes, size_t length) {
    add_name(json, name);
    add_string(json, bytes, length);
    add(json, ",", 1);
}

void json_text(Json *json, const char *name, const char *text) {
    if (text) {
        json_bytes(json, name, text, strlen(text));
    } else {
        json_raw(json, name, "null", 4);
    }
}

void json_number(Json *json, const char *name, double number) {
    char text[32];
    int length = snprintf(text, sizeof text, "%.15g", number);
    json_raw(json, name, isfinite(number) ? text : "null", isfinite(number) ? (size_t)length : 4);
}

void json_flag(Json *json, const char *name, bool flag) {
    json_raw(json, name, flag ? "true" : "false", flag ? 4 : 5);
}

static bool is_recorded(const char *kind) {
    static const char *const timed[] = {"input.", "main.", "dialog.", "run.", "answer.", "process."};

    if (!events.only_timing) {
        return true;
    }

    for (size_t i = 0; i < sizeof timed / sizeof *timed; i++) {
        if (strncmp(kind, timed[i], strlen(timed[i])) == 0) {
            return true;
        }
    }

    return false;
}

Event event_begin(const char *kind) {
    Event event = {.kind = is_recorded(kind) ? kind : NULL, .site = seen_site, .began = now_ms()};
    seen_site = (Site){0};

    return event;
}

void event_failed(Event *event, const char *message) {
    event->failed = true;
    snprintf(event->message, sizeof event->message, "%s", message);
}

void event_errno(Event *event, int number) {
    event_failed(event, strerror(number));
}

void event_lost(Event *event, bool ok, const char *function) {
    if (!ok) {
        event->failed = true;
        event->reason = function;
    }
}

static const char *code_of(const Event *event) {
    static const struct {
        const char *part;
        const char *code;
    } codes[] = {
        {"permission", "no_permission"}, {"not permitted", "no_permission"}, {"read-only", "no_permission"},
        {"quota", "disk_full"},          {"No such", "missing"},   {"no longer exists", "missing"}, {"Not a directory", "missing"},
        {"exists", "exists"},            {"already taken", "exists"},
        {"disk is full", "disk_full"},   {"No space", "disk_full"},  {"too large", "too_large"},
    };

    if (event->reason) {
        return "unknown";
    }

    if (event->code) {
        return event->code;
    }

    for (size_t i = 0; i < sizeof codes / sizeof *codes; i++) {
        if (strcasestr(event->message, codes[i].part)) {
            return codes[i].code;
        }
    }

    return "failed";
}

static void add_error(Json *line, const Event *event) {
    if (!event->failed) {
        json_raw(line, "error", "null", 4);
        return;
    }

    char message[300];
    snprintf(message, sizeof message, "not reported by %s", event->reason ? event->reason : "");
    json_open(line, "error", '{');
    json_text(line, "code", code_of(event));
    json_text(line, "message", event->reason ? message : event->message);

    if (event->reason) {
        json_text(line, "reason", message);
    }

    json_close(line, '}');
}

static void write_all(const char *bytes, size_t length) {
    while (length > 0) {
        ssize_t written = write(events.file, bytes, length);

        if (written < 0 && errno != EINTR) {
            _exit(1); // Nobody listens any more.
        }

        bytes += written > 0 ? written : 0;
        length -= written > 0 ? (size_t)written : 0;
    }
}

uint64_t event_end(Event *event) {
    if (!event->kind) {
        free(event->fields.bytes);
        return 0;
    }

    double now = now_ms();
    Json line = {0};
    char source[300];
    const char *part = event->site.file ? strstr(event->site.file, "src/") : NULL;
    snprintf(source, sizeof source, "%s:%d", part ? part : "", event->site.line);

    pthread_mutex_lock(&events.lock);
    uint64_t number = ++events.number;
    json_open(&line, NULL, '{');
    json_number(&line, "seq", (double)number);
    json_number(&line, "t", round((now - events.began) * 10) / 10);
    json_text(&line, "kind", event->kind);

    if (cause) {
        json_number(&line, "cause", (double)cause);
    } else {
        json_raw(&line, "cause", "null", 4);
    }

    json_text(&line, "thread", pthread_main_np() ? "main" : "background");
    json_text(&line, "source", part ? source : NULL);
    json_text(&line, "in", event->site.function);
    json_flag(&line, "ok", !event->failed);

    if (event->instant) {
        json_raw(&line, "ms", "null", 4);
    } else {
        json_number(&line, "ms", round((now - event->began) * 100) / 100);
    }

    add_error(&line, event);

    if (event->fields.length > 0) {
        add(&line, event->fields.bytes, event->fields.length);
    }

    json_close(&line, '}');
    line.bytes[line.length - 1] = '\n';
    write_all(line.bytes, line.length);
    pthread_mutex_unlock(&events.lock);
    free(line.bytes);
    free(event->fields.bytes);

    return number;
}

uint64_t event_now(Event *event) {
    event->instant = true;

    return event_end(event);
}

void events_start(int file, uint64_t first, bool only_timing) {
    events.file = file;
    events.number = first;
    events.only_timing = only_timing;
    events.began = now_ms();
}
