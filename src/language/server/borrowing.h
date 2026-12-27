#pragma once

#include "connection.h"

// clangd guesses the language of a header from the names of other files. In a project with C and Objective-C this looks
// for a command in the right language, in the background, and has clangd use it for the open header.
void borrow_command(Server *server);
// Forgets what the program was told, for when it stops.
void forget_borrowed(Server *server);
