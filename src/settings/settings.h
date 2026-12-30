#pragma once

#include "generated/settings.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    SETTING_NUMBER,
    SETTING_CHOICE,
} SettingKind;
typedef struct {
    const char *name;
    const char *wanted; // As a message says it.
    size_t place; // In Settings.
    size_t size;
    SettingKind kind;
    double least;
    double most;
    double initial; // Only of a number.
    const char *const *choices; // Ends with a NULL. The value is the index of one.
} Setting;
Settings settings_default(void);
// Reports every problem. A setting with a wrong value stays as it is, and one that isn't in the text gets its default.
// If the text isn't TOML, it returns false and leaves all of them alone.
bool settings_read(const char *text, size_t length, Settings *settings, void (*report)(const char *problem));
typedef struct {
    size_t start;
    size_t end;
    char text[64];
} SettingEdit;
// Finds what to replace to give a number another value. If it has that value already, that is nothing with nothing.
// Returns false if the text isn't TOML, or has something else in the number's place.
bool settings_edit(const char *text, size_t length, SettingId id, double value, SettingEdit *edit);
// Owned bytes.
char *settings_edited(const char *text, size_t length, const SettingEdit *edit, size_t *new_length);
// The text of a new file, which the caller frees.
char *settings_template(void);
