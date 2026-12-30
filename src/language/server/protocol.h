#pragma once

#include "connection.h"

typedef struct {
    char *bytes; // NULL if it couldn't be written.
    size_t length;
} WrittenMessage;
yyjson_mut_doc *new_message(void);
yyjson_mut_doc *new_call(const char *method, yyjson_mut_val **parameters);
yyjson_mut_doc *new_document_call(const Document *about, const char *method, yyjson_mut_val **parameters,
                                  yyjson_mut_val **document);
void add_position(yyjson_mut_doc *message, yyjson_mut_val *object, const char *name, const Buffer *text, size_t offset);
// Both take the message. send_request returns the id of the answer.
void send_message(Server *server, yyjson_mut_doc *message);
int send_request(Server *server, yyjson_mut_doc *message);
// Only clangd understands these two.
void send_command(Server *server, char *path);
void send_commands(Server *server, const ReadFile *files, size_t count);
void send_opened(Server *server, const Document *opened);
// Works on any thread. send_written_opened takes the message.
WrittenMessage write_opened(const Document *opened);
void send_written_opened(Server *server, const Document *opened, WrittenMessage message);
void send_changed(Server *server, const Buffer *text, Change change);
void send_about_document(Server *server, const Document *about, const char *method);
Position position_in(yyjson_val *position);
size_t read_position(const Buffer *text, yyjson_val *position);
typedef struct {
    yyjson_val *item;
    Position start;
    Position end;
} RangedItem;
// Returns them in the order of the text, as each one could need a walk through a long line again otherwise. The caller
// frees them.
RangedItem *read_ranges(yyjson_val *list, size_t *count);
