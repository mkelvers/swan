#pragma once

#include "download.h"

#include <yyjson.h>

// Adds what languages.toml has the server told when it starts. An option that names something missing is left out.
void add_options(yyjson_mut_doc *message, yyjson_mut_val *parameters, const Language *language,
                 const ServerCommand *command, const char *lone_file);
// Whether the server has to be told about each file that is in no project when it starts.
bool options_name_lone_file(const Language *language);
