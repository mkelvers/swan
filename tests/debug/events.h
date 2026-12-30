#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Growing JSON. Every value that is added brings its own comma, so the last one is removed when something closes.
typedef struct {
    char *bytes;
    size_t length;
    size_t capacity;
} Json;
void json_open(Json *json, const char *name, char bracket);
void json_close(Json *json, char bracket);
// A name is NULL in a list. Bytes that aren't UTF-8 become replacement characters.
void json_text(Json *json, const char *name, const char *text);
void json_bytes(Json *json, const char *name, const char *bytes, size_t length);
void json_number(Json *json, const char *name, double number);
void json_flag(Json *json, const char *name, bool flag);
void json_raw(Json *json, const char *name, const char *value, size_t length);

typedef struct {
    const char *file;
    int line;
    const char *function;
} Site;
// Where Swan called a platform function from. The call after it takes it.
extern _Thread_local Site seen_site;
// The event that led to what runs now.
extern _Thread_local uint64_t cause;

typedef struct {
    const char *kind; // NULL if it isn't recorded.
    Json fields;
    Site site;
    double began;
    bool failed;
    bool instant;
    char message[256];
    const char *code; // Only if the message doesn't tell it.
    const char *reason;
} Event;
// Time counts from here to the end.
Event event_begin(const char *kind);
void event_failed(Event *event, const char *message);
void event_errno(Event *event, int number);
// Swan doesn't say why the function failed.
void event_lost(Event *event, bool ok, const char *function);
// Returns its number, or 0.
uint64_t event_end(Event *event);
// Something that takes no time.
uint64_t event_now(Event *event);
void events_start(int file, uint64_t first, bool only_timing);
double now_ms(void);
