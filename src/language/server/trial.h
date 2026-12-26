#pragma once

#include "language/syntax/languages.h"

// Starts a version that was only just downloaded, and answers whether it is ready to work.
void try_server(const Language *language, const char *version, void (*done)(bool works));
// Without an answer.
void stop_trial(void);
