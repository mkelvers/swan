#pragma once

#include "events.h"

#include "platform/platform.h"
#include "seen.h" // With it, the compiler sees when a recorder no longer has the types of the real one.

#include <yyjson.h>

typedef struct {
    _Atomic int jobs;
    int requests;
    int progress;
    bool dirty;
    bool quit;
    double last_change;
} Pending;
extern Pending pending;
// In milliseconds, or -1 if there is none. Timers that only blink or guard something don't count.
double next_timer(void);
// Lets the main thread go on, and draws. Anything can change meanwhile, also what the caller points to.
void pump(double seconds);

// A turn inside another is part of that one.
typedef struct {
    uint64_t cause;
    double cpu;
    double instructions;
    double wall;
} Turn;
typedef struct {
    double cpu_ms;
    double instructions;
    const char *what;
} Busy;
extern Busy longest;
Turn turn_begin(uint64_t because);
void turn_end(Turn turn, const char *what);
double main_cpu_ms(void);
// The instructions of this thread hardly vary between runs. Those of the whole process also have the background work.
double main_instructions(void);
double all_instructions(void);

extern bool records_text;
// Blocks until the next line of input, and ends the program if that isn't an answer. The caller frees it. NULL if it is
// empty.
char *next_answer(void);
// Swan ignores the answer.
void ask_server(PlatformProcess *process, const char *method, yyjson_val *parameters);
// As if the server had sent it.
void server_says(PlatformProcess *process, const char *method, yyjson_val *parameters);
// The server no longer gets such requests. Takes the answer: "result":… or "error":…. NULL lets the server answer again.
void answer_instead(const char *method, char *answer);
int process_pid(PlatformProcess *process);
