#pragma once

#include "language/syntax/languages.h"

void try_server(const Language *language, const char *version, void (*done)(bool works));
// `done` is then never called.
void stop_trial(void);
