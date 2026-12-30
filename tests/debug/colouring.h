#pragma once

#include "events.h"

#include "language/syntax/syntax.h"
#include "sides.h"

const char *kind_name(Kind kind);
// The kind of every byte, and how far Swan got with parsing.
void describe_colors(Json *json, const Side *side);
