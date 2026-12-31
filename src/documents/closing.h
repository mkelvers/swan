#pragma once

#include "tabs.h"

// These wait for anything that is still on its way to the disk, and for the answer to any open question.
void change_workspace(const char *folder);
void close_workspace(void);
void close_tab(Tab *tab);
// Asks the user. Returns false as well while the text is being saved.
bool may_discard(void);
// Call it after anything that closing waits for.
void go_on_closing(void);
// Also what waits for the whole workspace.
void cancel_closing(uint64_t tab);
void begin_question(void);
void end_question(void);
// While a question is open, calls `again` a moment later and returns true. Anything in the background that ends has to
// wait, or it could close or change the tab that the question is about.
bool wait_for_answer(void (*again)(void *context), void *context);
void stop_closing(void);
