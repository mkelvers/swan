#pragma once

#include "platform.h"

void fake_reset(void);
void fake_file(const char *path, const char *text);
void fake_file_bytes(const char *path, const char *bytes, size_t length);
const char *fake_contents(const char *path);
void fake_finish_work(void);
void fake_wait(double seconds);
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
