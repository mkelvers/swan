#include "examples.h"

#include "fake_server.h"
#include "language/server/messages.h"
#include "language/server/positions.h"
#include "language/server/server.h"
#include "language/syntax/headers.h"

#include <unistd.h>

static Server *open_server(Server *previous, const char *path, const Buffer *text) {
    return server_open(previous, language_for(path), path, text);
}

static bool exists(const char *path, const Buffer *text) {
    return server_exists(language_for(path), path, text);
}

static bool fits(const Server *server, const char *path, const Buffer *text) {
    return server_fits(server, language_for(path), path, text);
}

static Buffer *text_of(const char *text) {
    char *copy = strdup(text);

    return buffer_new(copy, strlen(copy));
}

static yyjson_val *at(yyjson_val *value, const char *path) {
    char part[64];
    int size;

    for (; *path; path += size + (path[size] == '.')) {
        size = (int)strcspn(path, ".");
        snprintf(part, sizeof part, "%.*s", size, path);
        value = *part >= '0' && *part <= '9' ? yyjson_arr_get(value, (size_t)atoi(part)) : yyjson_obj_get(value, part);
    }

    return value;
}

static void test_inbox(void) {
    static const char stream[] = "Content-Length: 2\r\n\r\n{}"
                                 "Content-Type: x\r\ncontent-length:3\r\n\r\n[1]"
                                 "Content-Length: 0\r\n\r\n";
    const char *body;
    size_t length;

    for (size_t step = 1; step < sizeof stream; step++) {
        Inbox inbox = {0};
        char bodies[16] = "";

        for (size_t i = 0; i < sizeof stream - 1; i += step) {
            size_t rest = sizeof stream - 1 - i;
            inbox_add(&inbox, stream + i, step < rest ? step : rest);

            while (inbox_next(&inbox, &body, &length) == INBOX_MESSAGE) {
                snprintf(bodies + strlen(bodies), sizeof bodies - strlen(bodies), "%.*s;", (int)length, body);
            }
        }

        CHECK(strcmp(bodies, "{};[1];;") == 0);
        CHECK(inbox_next(&inbox, &body, &length) == INBOX_WAITING);
        inbox_clear(&inbox);
    }

    static const char *const broken[] = {
        "Hello\r\n\r\n", "Content-Length: x\r\n\r\n", "Content-Length: -1\r\n\r\n", "Content-Length: 1 2\r\n\r\n",
        "Content-Length: 99999999999999999999999\r\n\r\n",
    };

    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
        Inbox inbox = {0};
        inbox_add(&inbox, broken[i], strlen(broken[i]));
        CHECK(inbox_next(&inbox, &body, &length) == INBOX_BROKEN);
        inbox_clear(&inbox);
    }

    Inbox inbox = {0};
    char *noise = calloc(1, 10000);
    inbox_add(&inbox, noise, 10000);
    CHECK(inbox_next(&inbox, &body, &length) == INBOX_BROKEN);
    inbox_clear(&inbox);
    free(noise);
}

static void test_positions(void) {
    Buffer *text = text_of("a\xF0\x9F\x98\x80z\r\n\xC3\xA6\xFF!\n");
    CHECK(position_at(text, 5).unit == 3 && position_offset(text, (Position){0, 3}) == 5);
    // A position inside a pair of units goes before the character.
    CHECK(position_offset(text, (Position){0, 2}) == 1);
    CHECK(position_offset(text, (Position){0, 99}) == 6);
    CHECK(position_at(text, 11).line == 1 && position_at(text, 11).unit == 2);
    CHECK(position_offset(text, (Position){99, 0}) == buffer_length(text));
    size_t length;
    char *repaired = position_text(text, 8, 12, &length);
    CHECK(length == 6 && memcmp(repaired, "\xC3\xA6\xEF\xBF\xBD!", 6) == 0);
    free(repaired);
    buffer_free(text);
}

static void test_conversation(void) {
    Buffer *text = text_of("int a;\n");
    Server *server = open_server(NULL, "/work/my code/a.c", text);
    CHECK(strcmp(fake.program, "clangd") == 0 && strcmp(fake.program_folder, "/work/my code") == 0);
    // What is typed before the server is ready is part of the text that it gets.
    buffer_replace(text, 0, 3, "char", 4);
    server_update(server, text);
    Sent sent = take_sent();
    CHECK(sent.count == 1 && is_call(sent_at(&sent, 0), "initialize"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 0), "params.rootUri"), "file:///work/my%20code"));
    char answer[256];
    snprintf(answer, sizeof answer,
             "{\"id\":%d,\"result\":{\"capabilities\":{\"textDocumentSync\":{\"change\":2,\"save\":{}}}}}",
             request_id(sent_at(&sent, 0)));
    free_sent(&sent);
    say(answer);
    sent = take_sent();
    CHECK(sent.count == 2 && is_call(sent_at(&sent, 0), "initialized"));
    CHECK(is_call(sent_at(&sent, 1), "textDocument/didOpen"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.uri"), "file:///work/my%20code/a.c"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.languageId"), "c"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.text"), "char a;\n"));
    free_sent(&sent);

    server_update(server, text);
    server_saved(server);
    sent = take_sent();
    CHECK(sent.count == 1 && is_call(sent_at(&sent, 0), "textDocument/didSave"));
    free_sent(&sent);

    // Every question from the server gets an answer.
    say("{\"id\":\"q\",\"method\":\"workspace/configuration\",\"params\":{\"items\":[{},{}]}}");
    say("{\"id\":7,\"method\":\"client/registerCapability\",\"params\":{}}");
    say("{\"id\":8,\"method\":\"something/new\"}");
    say("{\"method\":\"$/progress\"}");
    sent = take_sent();
    CHECK(sent.count == 3 && yyjson_equals_str(at(sent_at(&sent, 0), "id"), "q"));
    CHECK(yyjson_arr_size(at(sent_at(&sent, 0), "result")) == 2);
    CHECK(yyjson_is_null(at(sent_at(&sent, 1), "result")) && at(sent_at(&sent, 1), "result"));
    CHECK(yyjson_get_int(at(sent_at(&sent, 2), "error.code")) == -32601);
    free_sent(&sent);

    // A file next to it keeps the program, and so does one without a project. One of another project gets a new one.
    server = open_server(server, "/work/my code/b.c", text);
    CHECK(fake.programs_started == 1);
    sent = take_sent();
    CHECK(sent.count == 2 && is_call(sent_at(&sent, 0), "textDocument/didClose"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.uri"), "file:///work/my%20code/b.c"));
    free_sent(&sent);
    server = open_server(server, "/system/stdio.h", text);
    CHECK(fake.programs_started == 1);
    fake_file("/other/.clangd", "");
    server = open_server(server, "/other/src/c.c", text);
    CHECK(strcmp(fake.program_folder, "/other") == 0);
    CHECK(fake.programs_started == 2 && fake.programs_stopped == 1);
    server = open_server(server, "/elsewhere/notes.txt", text);
    CHECK(!server && fake.programs_stopped == 2);
    CHECK(!server_open(NULL, NULL, NULL, text));
    buffer_free(text);
    fake_reset();
}

static void change(Server *server, Buffer *text, size_t start, size_t end, const char *new) {
    buffer_replace(text, start, end, new, strlen(new));
    server_update(server, text);
}

static void check_problem(Server *server, size_t index, size_t start, size_t end, const char *message) {
    size_t count;
    const Problem *problems = server_problems(server, "/a b.c", &count);
    CHECK(index < count);
    CHECK(problems[index].start == start && problems[index].end == end);
    CHECK(strcmp(problems[index].message, message) == 0);
}

static void expect_question(int count) {
    Sent sent = take_sent();
    int asked = 0;

    for (size_t i = 0; i < sent.count; i++) {
        asked += is_call(sent_at(&sent, i), "textDocument/diagnostic");
    }

    free_sent(&sent);
    CHECK(asked == count);
}

static size_t problem_count(Server *server) {
    size_t count;
    server_problems(server, "/a b.c", &count);

    return count;
}

#define PULLED(message) \
    "{\"kind\":\"full\",\"items\":[{\"range\":{\"start\":{\"line\":0,\"character\":4},\"end\":{\"line\":0,\"character\":5}}," \
    "\"severity\":1,\"message\":\"" message "\"}]}"

// Some servers only tell problems when they are asked.
static void test_pulled_problems(void) {
    Buffer *text = text_of("int a;\n");
    Server *server = open_server(NULL, "/a b.c", text);
    begin_server("{\"textDocumentSync\":2,\"diagnosticProvider\":{\"interFileDependencies\":true}}");
    CHECK(say_result("textDocument/diagnostic", PULLED("first")));
    check_problem(server, 0, 4, 5, "first");

    // They may also say that there are none, without having been asked.
    say_problems("file:///a%20b.c", 1, (const SaidProblem[]){{0}});
    CHECK(problem_count(server) == 1);

    // While it is busy with one question it gets no other, and an answer about an older text isn't used.
    change(server, text, 0, 0, "x");
    Sent sent = take_sent();
    int id = request_id(sent_at(&sent, sent.count - 1));
    free_sent(&sent);
    change(server, text, 0, 0, "y");
    change(server, text, 0, 0, "z");
    expect_question(0);
    char answer[400];
    snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":%s}", id, PULLED("old"));
    say(answer);
    check_problem(server, 0, 7, 8, "first");
    CHECK(say_result("textDocument/diagnostic", "{\"kind\":\"full\",\"items\":[]}"));
    CHECK(problem_count(server) == 0);
    expect_question(0);

    // Saving can change what other files mean.
    server_saved(server);
    CHECK(say_result("textDocument/diagnostic", PULLED("saved")));
    CHECK(problem_count(server) == 1);

    // One that gives up is asked again, but not for ever.
    server_saved(server);
    int tries = 0;

    for (;; tries++) {
        sent = take_sent();
        id = sent.count ? request_id(sent_at(&sent, sent.count - 1)) : 0;
        free_sent(&sent);

        if (!id) {
            break;
        }

        snprintf(answer, sizeof answer, "{\"id\":%d,\"error\":{\"code\":-32802}}", id);
        say(answer);
    }

    CHECK(tries == 4 && problem_count(server) == 1);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static void test_problems(void) {
    Buffer *text = text_of("int \xF0\x9F\x98\x80 = one;\nint b = two;\n");
    Server *server = open_server(NULL, "/a b.c", text);
    begin_server("{\"textDocumentSync\":2}");
    size_t count;
    server_problems(server, "/a b.c", &count);
    CHECK(count == 0);
    const SaidProblem none[] = {{0}};
    const SaidProblem two[] = {{1, 8, 11, 2, "second"}, {0, 9, 12, 1, "first"}, {0}};
    const SaidProblem far[] = {{99, 0, 5, 1, "far"}, {0}};
    say_problems("file:///a%20b.c", 1, two);
    server_problems(server, "/a b.c", &count);
    CHECK(count == 2);
    check_problem(server, 0, 11, 14, "first");
    check_problem(server, 1, 24, 27, "second");
    CHECK(server_problems(server, "/a b.c", &count)[0].severity == PROBLEM_ERROR);
    CHECK(server_problems(server, "/a b.c", &count)[1].severity == PROBLEM_WARNING);

    // They follow the text until the server has looked again, and what is about an older text or another file is ignored.
    change(server, text, 0, 0, "ab");
    check_problem(server, 0, 13, 16, "first");
    change(server, text, 16, 16, "s");
    check_problem(server, 0, 13, 16, "first");
    check_problem(server, 1, 27, 30, "second");
    change(server, text, 14, 15, "");
    check_problem(server, 0, 13, 15, "first");
    say_problems("file:///a%20b.c", 1, none);
    say_problems("file:///other.c", 4, none);
    server_problems(server, "/a b.c", &count);
    CHECK(count == 2);
    change(server, text, 12, 18, "");
    check_problem(server, 0, 20, 23, "second");
    say_problems("file:///a b.c", 5, far);
    check_problem(server, 0, buffer_length(text), buffer_length(text), "far");
    CHECK(fake_program_end());
    server_problems(server, "/a b.c", &count);
    CHECK(count == 0);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static int answers;

static void answered(void) {
    answers++;
}

static void test_suggestions(void) {
    Buffer *text = text_of("a = pr;\n");
    Server *server = open_server(NULL, "/a.c", text);
    CHECK(!server_suggest(server, 6, 0, answered));
    begin_server("{\"textDocumentSync\":2,\"completionProvider\":{\"triggerCharacters\":[\".\",\">\"]}}");
    CHECK(server_triggers(server, '.') && !server_triggers(server, 'a') && !server_triggers(server, 0));
    size_t count;
    bool incomplete;
    CHECK(server_suggest(server, 6, 0, answered));
    CHECK(server_suggest(server, 6, '.', answered));
    Sent sent = take_sent();
    yyjson_val *last = sent_at(&sent, sent.count - 1);
    CHECK(is_call(sent_at(&sent, sent.count - 2), "$/cancelRequest"));
    CHECK(yyjson_get_int(at(last, "params.position.character")) == 6);
    CHECK(yyjson_equals_str(at(last, "params.context.triggerCharacter"), "."));
    int id = request_id(last);
    free_sent(&sent);

    // More was typed before the answer came.
    change(server, text, 6, 6, "in");
    char answer[2048];
    static const char items[] =
        "{\"isIncomplete\":true,\"items\":[{\"label\":\" print\",\"kind\":3,\"detail\":\"int\",\"textEdit\":{\"newText\":"
        "\"print\",\"range\":{\"start\":{\"line\":0,\"character\":4},\"end\":{\"line\":0,\"character\":6}}},"
        "\"additionalTextEdits\":[{\"newText\":\"x\",\"range\":{\"start\":{\"line\":0,\"character\":7},"
        "\"end\":{\"line\":0,\"character\":7}}}]},{\"label\":\"probe\",\"insertText\":\"probe()\"},{\"kind\":1},"
        "{\"label\":\"far\",\"textEdit\":{\"newText\":\"\",\"range\":{\"start\":{\"line\":1,\"character\":0},"
        "\"end\":{\"line\":1,\"character\":0}}}}]}";
    snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":[]}", id - 1);
    say(answer);
    CHECK(answers == 0);
    snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":%s}", id, items);
    say(answer);
    const Suggestion *found = server_suggestions(server, &count, &incomplete);
    CHECK(answers == 1 && count == 2 && incomplete);
    CHECK(strcmp(found[0].label, "print") == 0 && strcmp(found[0].detail, "int") == 0 && found[0].kind == KIND_FUNCTION);
    TextEdit edit = server_edit_now(server, found[0].edits[0]);
    CHECK(edit.start == 4 && edit.end == 8);
    CHECK(found[0].edit_count == 2 && server_edit_now(server, found[0].edits[1]).start == 9);
    edit = server_edit_now(server, found[1].edits[0]);
    CHECK(edit.start == 4 && edit.end == 8 && strcmp(edit.text, "probe()") == 0);

    // The old ones stay until new ones come, but not when the server is gone.
    CHECK(server_suggest(server, 8, 0, answered));
    server_suggestions(server, &count, &incomplete);
    CHECK(count == 2 && fake_program_end() && answers == 2);
    server_suggestions(server, &count, &incomplete);
    CHECK(count == 0);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static char heard[256];

static bool heard_markdown;

static void described(const char *text, bool markdown) {
    heard_markdown = markdown;
    snprintf(heard, sizeof heard, "%s", text ? text : "nothing");
}

static void defined(const char *path, Position start, Position end) {
    snprintf(heard, sizeof heard, "%s:%zu:%zu-%zu:%zu", path ? path : "nowhere", start.line, start.unit, end.line, end.unit);
}

static void found_uses(const Use *uses, size_t count) {
    snprintf(heard, sizeof heard, "%zu uses", count);

    for (size_t i = 0; i < count; i++) {
        size_t length = strlen(heard);
        snprintf(heard + length, sizeof heard - length, " %zu-%zu", uses[i].start, uses[i].end);
    }
}

static void check_description(Server *server, const char *result, const char *wanted) {
    CHECK(server_describe(server, "/a.c", 0, described) && say_result("textDocument/hover", result));
    CHECK(strcmp(heard, wanted) == 0);
}

static void check_definition(Server *server, const char *result, const char *wanted) {
    CHECK(server_define(server, "/a.c", 0, defined) && say_result("textDocument/definition", result));
    CHECK(strcmp(heard, wanted) == 0);
}

static void test_questions(void) {
    Buffer *text = text_of("a;\n");
    Server *server = open_server(NULL, "/a.c", text);
    begin_server("{\"textDocumentSync\":2,\"hoverProvider\":true}");
    CHECK(!server_define(server, "/a.c", 0, defined));
    server_close(server);
    server = open_server(NULL, "/a.c", text);
    begin_server("{\"textDocumentSync\":2,\"hoverProvider\":{},\"definitionProvider\":true}");
    check_description(server, "{\"contents\":{\"kind\":\"plaintext\",\"value\":\"int a\"}}", "int a");
    check_description(server, "{\"contents\":\"int a\"}", "int a");
    check_description(server, "{\"contents\":[{\"language\":\"c\",\"value\":\"int a\"},\"\",\"More.\"]}", "```c\nint a\n```\n\nMore.");
    check_description(server, "{\"contents\":{\"language\":\"c\",\"value\":\"a ``` b\"}}", "````c\na ``` b\n````");
    CHECK(heard_markdown);
    check_description(server, "{\"contents\":{\"kind\":\"plaintext\",\"value\":\"`a`\"}}", "`a`");
    CHECK(!heard_markdown);
    check_description(server, "{\"contents\":\"\"}", "nothing");
    check_description(server, "null", "nothing");
    static const char place[] = "{\"uri\":\"file:///my%20b.h\",\"range\":{\"start\":{\"line\":3,\"character\":4},"
                                "\"end\":{\"line\":3,\"character\":9}}}";
    char list[256];
    snprintf(list, sizeof list, "[%s,{}]", place);
    check_definition(server, place, "/my b.h:3:4-3:9");
    check_definition(server, list, "/my b.h:3:4-3:9");
    check_definition(server, "[]", "nowhere:0:0-0:0");
    check_definition(server, "null", "nowhere:0:0-0:0");
    check_definition(server, "{\"uri\":\"jar:x\"}", "nowhere:0:0-0:0");

    // A link has a question of its own.
    CHECK(server_define(server, "/a.c", 0, defined) && server_find_link(server, "/a.c", 0, defined));
    Sent sent = take_sent();
    CHECK(sent.count == 2 && request_id(sent_at(&sent, 0)) != request_id(sent_at(&sent, 1)));

    for (size_t i = 0; i < 2; i++) {
        char answer[300];
        snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":%s}", request_id(sent_at(&sent, i)), place);
        heard[0] = 0;
        say(answer);
        CHECK(strcmp(heard, "/my b.h:3:4-3:9") == 0);
    }

    free_sent(&sent);

    // An answer about an older text is of no use.
    snprintf(heard, sizeof heard, "silence");
    CHECK(server_define(server, "/a.c", 0, defined));
    change(server, text, 0, 1, "b");
    CHECK(say_result("textDocument/definition", place) && strcmp(heard, "silence") == 0);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static void test_uses(void) {
    static const char method[] = "textDocument/documentHighlight";
    static const char uses[] = "[{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":1}}},"
                               "{\"range\":{\"start\":{\"line\":1,\"character\":2},\"end\":{\"line\":1,\"character\":3}}},"
                               "{\"range\":{\"start\":{\"line\":1,\"character\":0},\"end\":{\"line\":0,\"character\":0}}},{},7]";
    Buffer *text = text_of("a;\n  a;\n");
    Server *server = open_server(NULL, "/a.c", text);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses) && !server_find_uses(server, "/b.c", 0, found_uses));
    begin_server("{\"textDocumentSync\":2,\"documentHighlightProvider\":{}}");
    CHECK(say_result(method, uses) && strcmp(heard, "2 uses 0-1 5-6") == 0);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses) && say_result(method, "null") && strcmp(heard, "0 uses") == 0);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses));
    change(server, text, 0, 1, "b");
    CHECK(say_result(method, uses) && strcmp(heard, "0 uses") == 0);
    server_close(server);

    // Nobody hears about it if the text has changed before the server is ready, or if it can't tell.
    server = open_server(NULL, "/a.c", text);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses));
    change(server, text, 0, 1, "a");
    begin_server("{\"textDocumentSync\":2,\"documentHighlightProvider\":true}");
    CHECK(!say_result(method, uses));
    server_close(server);
    server = open_server(NULL, "/a.c", text);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses));
    begin_server("{\"textDocumentSync\":2}");
    CHECK(!say_result(method, uses) && !server_find_uses(server, "/a.c", 0, found_uses));
    server_close(server);
    CHECK(!server_find_uses(NULL, "/a.c", 0, found_uses));
    buffer_free(text);
    fake_reset();
}

static void found_references(const Reference *places, size_t count, bool private) {
    size_t length = (size_t)snprintf(heard, sizeof heard, "%s%zu:", private ? "private " : "", count);

    for (size_t i = 0; i < count; i++) {
        length += (size_t)snprintf(heard + length, sizeof heard - length, " %s%s:%zu:%zu", places[i].path,
                                   places[i].declaration ? "!" : "", places[i].start.line, places[i].start.unit);
    }
}

static void test_references(void) {
    static const char offers[] = "{\"textDocumentSync\":2,\"referencesProvider\":{}}";
    static const SaidPlace said_uses[] = {{"/b.c", 10, 2, 9}, {"/a%20b.c", 3, 0, 9}, {"/b.c", 9, 7, 9}, {0}};
    static const SaidPlace said_all[] = {
        {"/b.c", 9, 7, 9}, {"/a.h", 1, 4, 9}, {"/a%20b.c", 3, 0, 9}, {"/b.c", 10, 2, 9}, {"/b.c", 9, 1, 9},
        {0},
    };
    char uses[PLACES_LIMIT];
    char all[PLACES_LIMIT];
    list_places(uses, said_uses);
    list_places(all, said_all);
    static const char expected[] = "5: /a b.c:3:0 /a.h!:1:4 /b.c!:9:1 /b.c:9:7 /b.c:10:2";
    Buffer *text = text_of("a;\n");
    fake_file("/one/.clangd", "");
    Server *server = open_server(NULL, "/one/a.c", text);
    CHECK(server_has_project(server) && !server_wants_headers(server) && !server_wants_headers(NULL));
    server_close(server);
    server = open_server(NULL, "/a.c", text);
    CHECK(!server_has_project(server) && server_wants_headers(server));
    CHECK(!server_find_references(server, "/a.c", 0, found_references));
    begin_server(offers);

    // The answers can come in any order, and declarations are what only one of them has.
    for (int uses_first = 0; uses_first < 2; uses_first++) {
        CHECK(server_find_references(server, "/a.c", 0, found_references));
        *heard = 0;
        CHECK(say_references(all, uses, uses_first) && strcmp(heard, expected) == 0);
    }

    CHECK(server_find_references(server, "/a.c", 0, found_references) && say_references("null", "null", false));
    CHECK(strcmp(heard, "0:") == 0 && !server_find_references(server, "/b.c", 0, found_references));

    // Only what clangd names after the file itself is private to it, and nothing in a header is.
    static const char *const symbols[][2] = {{"[{\"usr\":\"c:a.c@7@F@f@x\"}]", "private 0:"},
                                             {"[{\"usr\":\"c:@F@f\"}]", "0:"},
                                             {"[{\"usr\":\"c:a.c@F@f\"},{\"usr\":\"c:a.cc@F@f\"}]", "0:"},
                                             {"[{}]", "0:"},
                                             {"null", "0:"}};

    for (size_t i = 0; i < sizeof symbols / sizeof *symbols; i++) {
        CHECK(server_find_references(server, "/a.c", 0, found_references));
        Sent sent = take_sent();
        CHECK(sent.count == 3 && is_call(sent_at(&sent, 0), "textDocument/symbolInfo"));
        int id = request_id(sent_at(&sent, 0));
        free_sent(&sent);
        char answer[256];

        for (int j = 0; j < 3; j++) {
            snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":%s}", id + j, j == 0 ? symbols[i][0] : "[]");
            say(answer);
        }

        CHECK(strcmp(heard, symbols[i][1]) == 0);
    }

    // Half an answer is none, whether the text changes or the server closes.
    *heard = 0;
    CHECK(server_find_references(server, "/a.c", 0, found_references) && say_result("textDocument/references", uses));
    change(server, text, 0, 1, "b");
    CHECK(server_find_references(server, "/a.c", 0, found_references) && say_result("textDocument/references", uses));
    CHECK(*heard == 0);
    server_close(server);
    server = open_server(NULL, "/a.c", text);
    begin_server("{\"textDocumentSync\":2}");
    CHECK(!server_find_references(server, "/a.c", 0, found_references));
    server_close(server);
    CHECK(!server_find_references(NULL, "/a.c", 0, found_references));
    buffer_free(text);
    fake_reset();
}

static void test_resting(void) {
    enum { LARGE = 16 * 1024 * 1024 + 1 };
    char *bytes = calloc(LARGE + 1, 1);
    Buffer *large = text_of(memset(bytes, 'a', LARGE));
    free(bytes);
    Buffer *text = text_of("a.");
    fake_file("/one/.clangd", "");
    fake_file("/two/.clangd", "");
    Server *server = open_server(NULL, "/one/a.c", text);
    CHECK(exists("/a.c", text) && !exists("/a.c", large));
    CHECK(!exists("/notes.txt", text) && !server_exists(NULL, NULL, text));
    CHECK(fits(server, "/one/b.c", text) && fits(server, "/system/stdio.h", text));
    CHECK(!fits(server, "/two/b.c", text) && !fits(server, "/one/b.c", large));
    CHECK(!fits(server, "/one/notes.txt", text) && !fits(NULL, "/one/b.c", text));

    // Resting before the server is ready leaves it without a file.
    server_rest(server);
    server_rest(NULL);
    begin_server("{\"textDocumentSync\":{\"change\":2,\"save\":true},\"hoverProvider\":true,"
                 "\"completionProvider\":{\"triggerCharacters\":[\".\"]}}");
    server_update(server, large);
    server_saved(server);
    size_t count;
    CHECK(!server_problems(server, "/one/a.c", &count) && count == 0 && !server_triggers(server, '.'));
    CHECK(!server_describe(server, "/one/a.c", 0, described) && !server_describe(server, NULL, 0, described));
    Sent sent = take_sent();
    CHECK(sent.count == 1 && is_call(sent_at(&sent, 0), "initialized"));
    free_sent(&sent);

    server = open_server(server, "/one/a.c", text);
    sent = take_sent();
    CHECK(sent.count == 1 && is_call(sent_at(&sent, 0), "textDocument/didOpen") && server_triggers(server, '.'));
    CHECK(fake.programs_started == 1);
    free_sent(&sent);
    server_rest(server);
    server_close(server);
    CHECK(fake.programs_stopped == 1);
    buffer_free(large);
    buffer_free(text);
    fake_reset();
}

static void check_order(const char *typed, const char *wanted) {
    static const char *const names[] = {"print", "sprint", "PRINT_ALL", "makePrint", "to_print", "pint", "zero"};
    Suggestion suggestions[7];
    SuggestionList list = {0};
    char order[256] = "";

    for (size_t i = 0; i < 7; i++) {
        suggestions[i] = (Suggestion){.filter = names[i], .order = "same"};
    }

    suggestions_filter(&list, suggestions, 7, typed, strlen(typed), 10);

    for (size_t i = 0; i < list.count; i++) {
        snprintf(order + strlen(order), sizeof order - strlen(order), "%s ", names[list.shown[i]]);
    }

    suggestions_clear(&list);

    if (strcmp(order, wanted) != 0) {
        fprintf(stderr, "\"%s\" gives %s\n", typed, order);
        abort();
    }
}

static void test_filter(void) {
    check_order("pri", "print PRINT_ALL makePrint to_print ");
    check_order("PRI", "PRINT_ALL print makePrint to_print ");
    check_order("pnt", "print PRINT_ALL makePrint to_print pint ");
    check_order("q", "");
    check_order("", "print sprint PRINT_ALL makePrint to_print pint zero ");

    SuggestionList list = {.count = 25, .rows = 10};
    suggestions_move(&list, -1);
    CHECK(list.selected == 24 && list.top == 15);
    suggestions_move(&list, 1);
    CHECK(list.selected == 0 && list.top == 0);
    suggestions_move(&list, 10);
    CHECK(list.selected == 10 && list.top == 1);
    suggestions_move(&list, 100);
    suggestions_scroll(&list, -3);
    CHECK(list.selected == 24 && list.top == 12);
    suggestions_scroll(&list, 100);
    CHECK(list.top == 15);
}

static void test_trouble(void) {
    Buffer *text = text_of("x");
    fake.programs_missing = true;
    Server *server = open_server(NULL, "/a.c", text);
    CHECK(server);
    buffer_replace(text, 0, 0, "y", 1);
    server_update(server, text);
    server_saved(server);
    fake.programs_missing = false;

    // The next file tries again.
    server = open_server(server, "/b.c", text);
    CHECK(fake.programs_started == 1 && strcmp(fake.program_folder, "/") == 0);
    begin_server("{\"textDocumentSync\":1}");
    CHECK(fake_program_end() && fake.programs_started == 2);
    // After a crash the server gets the text as it is now.
    buffer_replace(text, 0, 0, "z", 1);
    server_update(server, text);
    begin_server("{\"textDocumentSync\":1}");
    Sent sent = take_sent();
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.text"), "zyx"));
    free_sent(&sent);
    CHECK(fake_program_end() && fake_program_end() && !fake_program_end() && fake.programs_started == 3);
    server_update(server, text);
    server_close(server);

    server = open_server(NULL, "/a.c", text);
    CHECK(fake_program_write("Not a message\r\n\r\n", 17) == false);
    server_close(server);
    server = open_server(NULL, "/a.c", text);
    say("{\"id\":1,\"error\":{\"code\":1,\"message\":\"no\"}}");
    size_t length;
    CHECK(!fake_program_read(&length));
    server_close(server);
    buffer_free(text);
    fake_reset();
}

// Applies what Swan sends the way a server does, and expects to end up with the same text.
static void follow(Buffer *copy, yyjson_val *call) {
    yyjson_val *change = at(call, "params.contentChanges.0");
    yyjson_val *range = yyjson_obj_get(change, "range");
    yyjson_val *text = yyjson_obj_get(change, "text");
    size_t offsets[2] = {0, buffer_length(copy)};

    for (int i = 0; range && i < 2; i++) {
        yyjson_val *position = yyjson_obj_get(range, i == 0 ? "start" : "end");
        offsets[i] = position_offset(copy, (Position){yyjson_get_uint(yyjson_obj_get(position, "line")),
                                                      yyjson_get_uint(yyjson_obj_get(position, "character"))});
    }

    CHECK(offsets[0] <= offsets[1]);
    buffer_replace(copy, offsets[0], offsets[1], yyjson_get_str(text), yyjson_get_len(text));
}

static void test_edits(uint64_t seed) {
    static const char *const pieces[] = {"a", "\n", "\r\n", "\xF0\x9F\x98\x80", "\xC3\xA6", "\"\\", "", "word word word",
                                         "\xFF", "\xC3", "\xA6", "e\xCC\x81"};
    uint64_t random = seed * 7919 + 1;
    Buffer *text = text_of("one\ntwo\n");
    Buffer *copy = text_of("one\ntwo\n");
    Server *server = open_server(NULL, "/a.c", text);
    begin_server(seed % 4 ? "{\"textDocumentSync\":2}" : "{\"textDocumentSync\":1}");
    Sent sent = take_sent();
    free_sent(&sent);

    for (int i = 0; i < 200; i++) {
        size_t length = buffer_length(text);
        size_t start = random_number(&random) % (length + 1);
        size_t end = start + random_number(&random) % 6;
        const char *piece = pieces[random_number(&random) % (sizeof pieces / sizeof *pieces)];
        buffer_replace(text, start, end < length ? end : length, piece, strlen(piece));
        server_update(server, text);
        sent = take_sent();
        CHECK(sent.count <= 1);

        if (sent.count == 1) {
            follow(copy, sent_at(&sent, 0));
        }

        free_sent(&sent);
        size_t size;
        char *wanted = position_text(text, 0, buffer_length(text), &size);
        char *got = malloc(size + 1);
        CHECK(buffer_length(copy) == size && buffer_read(copy, 0, size, got) == size);
        CHECK(memcmp(got, wanted, size) == 0);
        free(wanted);
        free(got);
    }

    server_close(server);
    buffer_free(text);
    buffer_free(copy);
    fake_reset();
}

static char borrowed[1024];

// Opens the header, and notes the command that clangd is sent for it.
static Server *open_borrower(Server *server, const char *path, const char *code) {
    Buffer *text = text_of(code);
    server = server_open(server, language_in(path, text, NULL).language, path, text);
    buffer_free(text);
    fake_finish_work();
    Sent sent = take_sent();
    *borrowed = 0;

    for (size_t i = 0; i < sent.count; i++) {
        yyjson_val *changes = at(sent_at(&sent, i), "params.settings.compilationDatabaseChanges");
        yyjson_val *command = yyjson_obj_get(changes, path);
        yyjson_arr_iter words = yyjson_arr_iter_with(yyjson_obj_get(command, "compilationCommand"));

        if (command) {
            snprintf(borrowed, sizeof borrowed, "%s:", yyjson_get_str(yyjson_obj_get(command, "workingDirectory")));
        }

        for (yyjson_val *word; (word = yyjson_arr_iter_next(&words));) {
            size_t length = strlen(borrowed);
            snprintf(borrowed + length, sizeof borrowed - length, " %s", yyjson_get_str(word));
        }
    }

    free_sent(&sent);

    return server;
}

#define C_FILE "../src/one.c: clang -c ../src/one.c"
#define OBJC_FILE "../src/two.m: clang -c ../src/two.m"
#define BOTH C_FILE "|" OBJC_FILE
#define BORROWED_C "/w/out: clang -c ../src/one.c"
#define BORROWED_OBJC "/w/out: clang -c ../src/two.m"

// Takes files and their commands, as above, with | between them. What begins with [ is written as it is.
static void write_commands(const char *path, const char *files) {
    if (*files == '[') {
        fake_file(path, files);
        return;
    }

    yyjson_mut_doc *document = yyjson_mut_doc_new(NULL);
    yyjson_mut_val *entries = yyjson_mut_arr(document);
    yyjson_mut_doc_set_root(document, entries);

    while (*files) {
        size_t name = strcspn(files, ":");
        const char *command = files + name + 2;
        size_t length = strcspn(command, "|");
        yyjson_mut_val *entry = yyjson_mut_arr_add_obj(document, entries);
        yyjson_mut_obj_add_str(document, entry, "directory", "/w/out");
        yyjson_mut_obj_add_strn(document, entry, "file", files, name);
        yyjson_mut_obj_add_strn(document, entry, "command", command, length);
        files = command + length + (command[length] == '|');
    }

    char *text = yyjson_mut_write(document, 0, NULL);
    fake_file(path, text);
    free(text);
    yyjson_mut_doc_free(document);
}

static void test_borrowed(void) {
    static const char objc[] = "@class A;\n";
    static const char c[] = "int a;\n";
    static const struct {
        const char *database;
        const char *settings;
        const char *path;
        const char *text;
        const char *expected;
    } cases[] = {
        // The names are like those in the other language.
        {BOTH, "", "/w/src/one.h", objc, BORROWED_OBJC},
        {BOTH, "", "/w/src/two.h", c, BORROWED_C},
        {BOTH, "", "/w/src/two.c", c, ""},
        // Of several that fit, the one that is most like it.
        {BOTH "|/w/view/b.m: b|/w/view/a.m: a", "", "/w/view/c.h", objc, "/w/out: a"},
        {BOTH "|/w/lib/ONE_more.m: more|/w/lib/one.m: exact", "", "/w/lib/one.h", objc, "/w/out: exact"},
        // Nothing is like it, so it is the one before it in the order of the paths.
        {C_FILE "|/e/a.m: a|/e/k.m: k|/e/x.m: x", "", "/w/m.h", objc, "/w/out: x"},
        // Only one of the languages.
        {C_FILE, "", "/w/src/one.h", objc, ""},
        {OBJC_FILE "|a.S: a", "", "/w/src/one.h", c, ""},
        // One with its own command, also under another path.
        {BOTH "|./../src/one.h: own", "", "/w/src/one.h", objc, ""},
        {BOTH "|/link/one.h: own", "", "/w/src/one.h", objc, ""},
        // The header may be C++, although Swan takes it for C.
        {OBJC_FILE "|../src/three.cpp: cpp|../src/two.mm: mm", "", "/w/src/two.h", c, "/w/out: mm"},
        // An option says more than the name.
        {C_FILE "|one.c: clang -x objective-c one.c", "", "/w/src/one.h", objc, "/w/out: clang -x objective-c one.c"},
        {"[{\"directory\":\"/w\",\"file\":\"b.m\"},"
         "{\"directory\":\"/w\",\"file\":\"a.m\",\"arguments\":[\"cc\",\"-xc\",\"a b\"]}]", "", "/w/src/two.h", c,
         "/w: cc -xc a b"},
        {C_FILE "|a.m: /bin/ccache /bin/cc '-DA=\"b c\"' \"-DB=\\\"d\\\"\" e\\ f a.m", "", "/w/src/one.h",
         objc, "/w/out: /bin/cc -DA=\"b c\" -DB=\"d\" e f a.m"},
        // The project says where to look.
        {C_FILE, "CompileFlags:\n  CompilationDatabase: \"else\" # here\n", "/w/src/one.h", objc, "/w/out: else"},
        {BOTH, "CompileFlags:\n  CompilationDatabase: Ancestors\n", "/w/src/one.h", objc, BORROWED_OBJC},
        {BOTH, "CompileFlags:\n  CompilationDatabase: None\n", "/w/src/one.h", objc, ""},
        {BOTH, "If:\n  PathMatch: a\nCompileFlags:\n  CompilationDatabase: else\n", "/w/src/one.h", objc, ""},
        // Nothing to use.
        {"[{\"directory\":\"/w\"", "", "/w/src/one.h", objc, ""},
        {"[1,{},{\"directory\":7,\"file\":\"a\"},{\"directory\":\"/\",\"file\":\".\"},{\"directory\":\"/w\",\"file\":\"a.m\"},"
         "{\"directory\":\"/w\",\"file\":\"../../../b.c\",\"arguments\":[]}]", "", "/w/src/one.h", objc, ""},
    };

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        fake_file("/w/src/one.h", "");
        fake_link("/link/one.h", "/w/src/one.h");
        write_commands("/w/compile_commands.json", cases[i].database);
        write_commands("/w/else/compile_commands.json", C_FILE "|a.m: else");
        fake_file("/w/.clangd", cases[i].settings);
        Buffer *text = text_of(c);
        Server *server = open_server(NULL, "/w/main.c", text);
        buffer_free(text);
        begin_server("{}");
        server = open_borrower(server, cases[i].path, cases[i].text);

        if (strcmp(borrowed, cases[i].expected) != 0) {
            fprintf(stderr, "%zu: %s\n", i, borrowed);
            CHECK(!"the right command");
        }

        server_close(server);
        fake_reset();
    }

    // An edit can change the language, and the commands can change too.
    write_commands("/w/build/compile_commands.json", C_FILE);
    fake_file("/w/.clangd", "");
    Buffer *text = text_of(objc);
    Server *server = server_open(NULL, language_in("/w/src/one.h", text, NULL).language, "/w/src/one.h", text);
    begin_server("{}");
    server = open_borrower(server, "/w/src/one.h", objc);
    CHECK(!*borrowed);
    server = open_borrower(server, "/w/src/two.h", c);
    write_commands("/w/build/compile_commands.json", BOTH);
    server = open_borrower(server, "/w/src/one.h", c);
    CHECK(strcmp(borrowed, BORROWED_C) == 0);
    server = open_borrower(server, "/w/src/one.h", objc);
    CHECK(strcmp(borrowed, BORROWED_OBJC) == 0);

    // It is open twice by then, and only the mistakes of the second time count.
    int version = 0;
    size_t count;

    for (const SaidProblem said[] = {{0, 0, 1, 1, "wrong"}, {0}}; version < 20; version++) {
        say_problems("file:///w/src/one.h", version, said);
        server_problems(server, "/w/src/one.h", &count);

        if (count > 0) {
            break;
        }
    }

    CHECK(version == 6);
    server = open_borrower(server, "/w/src/two.h", c);

    // What clangd knows already isn't sent again.
    server = open_borrower(server, "/w/src/one.h", objc);
    CHECK(!*borrowed);
    server = open_borrower(server, "/w/src/two.h", c);

    // One that gets its own later has to get it from Swan.
    write_commands("/w/build/compile_commands.json", BOTH "|../src/one.h: own");
    server = open_borrower(server, "/w/src/one.h", objc);
    CHECK(strcmp(borrowed, "/w/out: own") == 0);
    server = open_borrower(server, "/w/src/two.h", c);
    write_commands("/w/build/compile_commands.json", C_FILE);
    server = open_borrower(server, "/w/src/one.h", objc);
    CHECK(strcmp(borrowed, BORROWED_C) == 0);

    // In the same folder, clangd takes compile_flags.txt last.
    fake_file("/w/src/compile_flags.txt", "");
    server = open_borrower(server, "/w/src/two.h", objc);
    CHECK(!*borrowed);

    // The answer can come when nobody waits for it any more.
    server = server_open(server, language_for("/w/src/one.h"), "/w/src/one.h", text);
    server_close(server);
    fake_finish_work();
    buffer_free(text);
    fake_reset();
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    use_languages("build/home");

    if (first == 0) {
        test_inbox();
        test_positions();
        test_conversation();
        test_problems();
        test_pulled_problems();
        test_suggestions();
        test_filter();
        test_questions();
            test_trouble();
        test_uses();
        test_references();
    test_resting();
        test_borrowed();
    }

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        test_edits(seed);
    }

    printf("server: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
