#pragma once

#include "connection.h"

yyjson_mut_doc *new_message(void);
yyjson_mut_doc *new_call(const char *method, yyjson_mut_val **parameters);
yyjson_mut_doc *new_document_call(const Document *about, const char *method, yyjson_mut_val **parameters,
                                  yyjson_mut_val **document);
void add_position(yyjson_mut_doc *message, yyjson_mut_val *object, const char *name, const Buffer *text, size_t offset);
// Both take the message. The second returns the number that the answer will have.
void send_message(Server *server, yyjson_mut_doc *message);
int send_request(Server *server, yyjson_mut_doc *message);
// How to compile the file, which only clangd understands.
void send_command(Server *server, const Language *language, char *path);
void send_commands(Server *server, const ReadFile *files, size_t count);
// The same with the command of another file, which clangd fits to this one.
void send_borrowed(Server *server, const char *path, const CompileCommand *command);
void send_opened(Server *server, const Document *opened);
void send_changed(Server *server, const Buffer *text, Change change);
void send_about_document(Server *server, const Document *about, const char *method);
Position position_in(yyjson_val *position);
size_t read_position(const Buffer *text, yyjson_val *position);
