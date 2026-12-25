#pragma once

#include "platform.h"

// A pretend operating system. Files live in memory, and background work and
// timers wait until a test lets them run.

void fake_reset(void);

void fake_file(const char *path, const char *text);
void fake_file_bytes(const char *path, const char *bytes, size_t length);

// The file's contents, or NULL. Always followed by a zero byte.
const char *fake_contents(const char *path);

// Runs background work that is waiting, including any that it starts.
void fake_finish_work(void);

// Lets time pass, running timers and background work as they come due.
void fake_wait(double seconds);

// Queues the answer to the next question. Asking without one fails the test.
void fake_answer(int button);
void fake_choose(const char *path);

typedef struct {
    char title[1200];
    bool modified;
    char clipboard[4096];
    size_t clipboard_length;
    bool writes_fail;
    bool quit;
    int questions;
    char last_question[256];
    const char *orphan;
} FakeState;

extern FakeState fake;
