#pragma once

#include "tabs.h"

// Closing waits until no question is open and nothing that it is about is being saved. Quitting also waits for copies and
// deletions. Only then does it ask about unsaved changes, so nothing can take it back after the answer.
void change_workspace(const char *folder);
void close_workspace(void);
void close_tab(Tab *tab);
// Asks the user. Returns false as well while the text is being saved.
bool may_discard(void);
// Call it after anything that closing waits for.
void go_on_closing(void);
void cancel_closing(void);
// Around everything that the user has to answer, as the code that asks still needs what would be gone.
void hold_closing(void);
void release_closing(void);
void stop_closing(void);
