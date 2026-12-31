#pragma once

#include "download.h"

#include <yyjson.h>

void add_options(yyjson_mut_doc *message, yyjson_mut_val *parameters, const Language *language,
                 const ServerCommand *command, const char *lone_file);
bool options_name_lone_file(const Language *language);
