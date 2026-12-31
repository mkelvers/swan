#pragma once

#include "generated/settings.h"

#include <stdbool.h>
#include <stddef.h>

#define SETTING_VALUE_LIMIT 320

typedef enum {
    SETTING_NUMBER,
    SETTING_CHOICE,
    SETTING_TEXT, // Ends with zeros up to its size.
} SettingKind;
typedef struct {
    const char *name;
    const char *wanted; // Completes "has to be …" in a message.
    size_t place;
    size_t size;
    SettingKind kind;
    double least;
    double most;
    const char *const *choices; // Ends with NULL. The value of the setting is an index.
} Setting;
Settings settings_default(void);
// Reports every problem. A setting with a wrong value stays as it is, and one that isn't in the text gets its default.
// Returns false and changes nothing if the text isn't TOML.
bool settings_read(const char *text, size_t length, Settings *settings, void (*report)(const char *problem));
bool settings_same(SettingId id, const Settings *one, const Settings *other);
void settings_copy(SettingId id, const Settings *from, Settings *to);
typedef struct {
    size_t start;
    size_t end;
    char text[SETTING_VALUE_LIMIT];
} SettingEdit;
// Gives this one setting the value that it has in `wanted`. The edit is empty if it has that already. Returns false if
// the text isn't TOML, or has another kind of value there.
bool settings_edit(const char *text, size_t length, SettingId id, const Settings *wanted, SettingEdit *edit);
// The value as the text has it, cut to the limit. Empty if the text isn't TOML, or has no value of the right kind there.
void settings_value(const char *text, size_t length, SettingId id, char value[SETTING_VALUE_LIMIT]);
// The caller frees the bytes.
char *settings_edited(const char *text, size_t length, const SettingEdit *edit, size_t *new_length);
// The caller frees it.
char *settings_template(void);
