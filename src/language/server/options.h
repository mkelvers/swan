#pragma once

#include "download.h"

#include <yyjson.h>

// An option that needs something missing is left out.
void add_options(yyjson_mut_doc *message, yyjson_mut_val *parameters, const Language *language,
                 const ServerCommand *command, const char *lone_file);
// True if the server has to start again for each file that is in no project.
bool options_name_lone_file(const Language *language);
