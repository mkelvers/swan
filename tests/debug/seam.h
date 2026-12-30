#pragma once

#include "events.h"

#include "platform/platform.h"
#include "seen.h" // The compiler then knows if a recorder no longer has the types of the real one.

#include <yyjson.h>

// What still has to happen before Swan is done with an input.
typedef struct {
    _Atomic int jobs; // One can begin another.
    int requests;
    int progress;
    bool dirty;
    bool quit;
    double last_change;
} Pending;
extern Pending pending;
// In milliseconds, or -1 if there is none. Those that only blink or guard something don't count.
double next_timer(void);
// Lets the main thread go on, and draws.
void pump(double seconds);

// One turn of the main thread. A turn inside another is part of that one.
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
// Those of this thread hardly vary between runs. Those of the whole process also have the background work.
double main_instructions(void);
double all_instructions(void);

// Whether events have the text of files and messages.
extern bool records_text;
// Waits for the line of input that answers the question. NULL if the answer is empty.
char *next_answer(void);
// Asks a language server directly. Swan ignores the answer.
void ask_server(PlatformProcess *process, const char *method, yyjson_val *parameters);
// Gives Swan a message as if the server had sent it.
void server_says(PlatformProcess *process, const char *method, yyjson_val *parameters);
// Answers such requests from now on, so that the server never gets them. The answer is owned: "result":… or "error":….
void answer_instead(const char *method, char *answer);
int process_pid(PlatformProcess *process);
