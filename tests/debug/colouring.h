#pragma once

#include "events.h"

#include "language/syntax/syntax.h"
#include "sides.h"

const char *kind_name(Kind kind);
void describe_colors(Json *json, const Side *side);
