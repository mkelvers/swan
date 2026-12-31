#include "examples.h"

#include "editor/text/unicode.h"
#include "editor/text/walk.h"
#include "fake_server.h"
#include "language/server/messages.h"
#include "language/server/positions.h"
#include "language/server/server.h"

#include <unistd.h>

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
    text = text_of("a\rb\r\r\nc\r");
    repaired = position_text(text, 0, buffer_length(text), &length);
    CHECK(length == 8 && memcmp(repaired, "a b \r\nc ", 8) == 0);
    free(repaired);
    repaired = position_text(text, 3, 5, &length);
    CHECK(length == 2 && memcmp(repaired, " \r", 2) == 0);
    free(repaired);
    buffer_free(text);
}

static size_t plain_units(const Buffer *text, size_t start, size_t end, size_t unit_limit, size_t *reached) {
    char *bytes = malloc(end - start + 1);
    buffer_read(text, start, end - start, bytes);
    size_t units = 0;
    size_t size;
    size_t i = 0;

    for (; i < end - start; i += size) {
        size_t more = unicode_decode(bytes + i, end - start - i, &size) > 0xFFFF ? 2 : 1;

        if (units + more > unit_limit) {
            break;
        }

        units += more;
    }

    free(bytes);
    *reached = start + i;

    return units;
}

static void check_position(const Buffer *text, size_t offset, size_t extra_units) {
    size_t line = buffer_line_at(text, offset);
    size_t start = buffer_line_start(text, line);
    size_t reached;
    size_t units = plain_units(text, start, offset, SIZE_MAX, &reached);
    Position position = position_at(text, offset);
    CHECK(position.line == line && position.unit == units);

    position.unit += extra_units;
    plain_units(text, start, buffer_line_end(text, line), position.unit, &reached);
    CHECK(position_offset(text, position) == reached);
}

static void test_position_before_split_character(void) {
    enum { LENGTH = 6000 };
    char *bytes = malloc(LENGTH);
    memset(bytes, 'x', LENGTH);
    Buffer *text = buffer_new(bytes, LENGTH);

    // Wherever a walk stopped to remember a place, the character before it can still change.
    for (size_t offset = 4080; offset < 4110; offset++) {
        buffer_replace(text, offset, offset, "\xE2", 1);
        check_position(text, LENGTH, 0);
        buffer_replace(text, offset + 1, offset + 1, "\x82\xAC", 2);
        check_position(text, LENGTH, 0);
        buffer_replace(text, offset, offset + 3, "", 0);
    }

    buffer_free(text);
}

static void test_long_lines(uint64_t seed) {
    enum { PARTS = 6000, LONGEST_PART = 12 };
    static const char *const parts[] = {"a", "plain text ", "\t", "\xC3\xA6", "\xE6\xBC\xA2", "\xF0\x9F\x98\x80",
                                        "e\xCC\x81", "\r", "\xF0\x9F", "\x98", "\xE2", "\xFF"};
    uint64_t random = seed * 0x9E3779B97F4A7C15u + 3;
    char *bytes = malloc(PARTS * LONGEST_PART);
    size_t filled = 0;

    for (size_t i = 0; i < PARTS; i++) {
        const char *part = i % 2500 == 2499 ? "\n" : parts[random_number(&random) % (sizeof parts / sizeof *parts)];
        memcpy(bytes + filled, part, strlen(part));
        filled += strlen(part);
    }

    Buffer *text = buffer_new(bytes, filled);
    Buffer *before = buffer_copy(text);

    for (int step = 0; step < 60; step++) {
        size_t offset = random_number(&random) % (buffer_length(text) + 1);

        if (step % 3 == 0) {
            const char *part = step % 15 == 0 ? "\n" : parts[random_number(&random) % (sizeof parts / sizeof *parts)];
            size_t removed = random_number(&random) % 5;
            size_t rest = buffer_length(text) - offset;
            buffer_replace(text, offset, offset + (removed < rest ? removed : rest), part, strlen(part));
        } else if (step % 20 == 19) {
            buffer_restore(text, before);
        } else if (step % 20 == 7) {
            buffer_free(before);
            before = buffer_copy(text);
        }

        // Drawing remembers columns along the same lines.
        size_t length = buffer_length(text);
        offset = random_number(&random) % (length + 1);
        walk_to_offset(text, buffer_line_at(text, offset), offset, 4);
        check_position(text, offset, random_number(&random) % 3);
        check_position(text, random_number(&random) % (length + 1), random_number(&random) % 3);
        check_position(before, random_number(&random) % (buffer_length(before) + 1), 1);
    }

    buffer_free(text);
    buffer_free(before);
}

static void test_conversation(void) {
    Buffer *text = text_of("int a;\n");
    Server *server = server_open(NULL, "/work/my code/a.c", text);
    CHECK(strcmp(fake.program, "clangd") == 0 && strcmp(fake.program_folder, "/work/my code") == 0);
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

    // Two tabs can have the same path, and share the document that the server has.
    Buffer *other = text_of("int b;\n");
    server_update(server, other);
    buffer_free(other);
    server_update(server, text);
    sent = take_sent();
    CHECK(sent.count == 2 && is_call(sent_at(&sent, 1), "textDocument/didChange"));
    free_sent(&sent);

    other = text_of("int c;\n");
    CHECK(server_open(server, "/work/my code/a.c", other) == server);
    buffer_free(other);
    sent = take_sent();
    CHECK(sent.count == 1 && is_call(sent_at(&sent, 0), "textDocument/didChange"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 0), "params.contentChanges.0.text"), "int c"));
    free_sent(&sent);
    server_update(server, text);
    sent = take_sent();
    free_sent(&sent);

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

    server = server_open(server, "/work/my code/b.c", text);
    CHECK(fake.programs_started == 1);
    sent = take_sent();
    CHECK(sent.count == 2 && is_call(sent_at(&sent, 0), "textDocument/didClose"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.uri"), "file:///work/my%20code/b.c"));
    free_sent(&sent);
    server = server_open(server, "/system/stdio.h", text);
    CHECK(fake.programs_started == 1);
    fake_file("/other/.clangd", "");
    server = server_open(server, "/other/src/c.c", text);
    CHECK(strcmp(fake.program_folder, "/other") == 0);
    CHECK(fake.programs_started == 2 && fake.programs_stopped == 1);
    server = server_open(server, "/elsewhere/notes.txt", text);
    CHECK(!server && fake.programs_stopped == 2);
    CHECK(!server_open(NULL, NULL, text));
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
    Server *server = server_open(NULL, "/a b.c", text);
    begin_server("{\"textDocumentSync\":2,\"diagnosticProvider\":{\"interFileDependencies\":true}}");
    CHECK(say_result("textDocument/diagnostic", PULLED("first")));
    check_problem(server, 0, 4, 5, "first");

    // Without having been asked, these servers may also say that there are none.
    say_problems("file:///a%20b.c", 1, (const SaidProblem[]){{0}});
    CHECK(problem_count(server) == 1);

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

    server_saved(server);
    CHECK(say_result("textDocument/diagnostic", PULLED("saved")));
    CHECK(problem_count(server) == 1);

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

// Some servers tell a part of the problems when they are asked, and the rest by themselves.
static void test_told_and_pulled(void) {
    Buffer *text = text_of("int a;\n");
    Server *server = server_open(NULL, "/a b.c", text);
    begin_server("{\"textDocumentSync\":2,\"diagnosticProvider\":{}}");
    CHECK(say_result("textDocument/diagnostic", PULLED("both")));
    const SaidProblem told[] = {{0, 4, 5, 2, "both"}, {0, 0, 3, 1, "told"}, {0}};
    say_problems("file:///a%20b.c", 1, told);
    CHECK(problem_count(server) == 2);
    check_problem(server, 0, 0, 3, "told");
    check_problem(server, 1, 4, 5, "both");
    size_t count;
    CHECK(server_problems(server, "/a b.c", &count)[1].severity == PROBLEM_ERROR);
    server_saved(server);
    CHECK(say_result("textDocument/diagnostic", "{\"kind\":\"full\",\"items\":[]}"));
    say_problems("file:///a%20b.c", 1, told);
    CHECK(server_problems(server, "/a b.c", &count)[1].severity == PROBLEM_WARNING);
    server_saved(server);
    CHECK(say_result("textDocument/diagnostic", PULLED("both")));
    CHECK(server_problems(server, "/a b.c", &count)[1].severity == PROBLEM_ERROR && count == 2);

    // A server says this when it has read more.
    say("{\"id\":9,\"method\":\"workspace/diagnostic/refresh\"}");
    CHECK(say_result("textDocument/diagnostic", PULLED("pulled")));
    CHECK(problem_count(server) == 3);
    say_problems("file:///a%20b.c", 1, (const SaidProblem[]){{0}});
    CHECK(problem_count(server) == 1);
    check_problem(server, 0, 4, 5, "pulled");
    server_close(server);
    buffer_free(text);
    fake_reset();
}

enum { MANY = 300 };

static char *write_many(const char *before, const char *message, const char *after) {
    char *text = malloc(200 * MANY);
    int length = snprintf(text, 200, "%s[", before);

    for (int line = MANY; line-- > 0;) {
        length += snprintf(text + length, 200,
                           "{\"range\":{\"start\":{\"line\":%d,\"character\":4},\"end\":{\"line\":%d,\"character\":5}},"
                           "\"severity\":2,\"message\":\"%s\"}%s",
                           line, line, message, line > 0 ? "," : "");
    }

    snprintf(text + length, 200, "]%s", after);

    return text;
}

static void tell_many(int version, const char *message) {
    char before[200];
    snprintf(before, sizeof before,
             "{\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\"file:///a%%20b.c\",\"version\":%d,"
             "\"diagnostics\":", version);
    char *said = write_many(before, message, "}}");
    say(said);
    free(said);
}

static void test_many_problems(void) {
    char *lines = calloc(MANY, 8);

    for (int i = 0; i < MANY; i++) {
        strcat(lines + 7 * i, "int a;\n");
    }

    Buffer *text = text_of(lines);
    free(lines);
    Server *server = server_open(NULL, "/a b.c", text);
    begin_server("{\"textDocumentSync\":2,\"diagnosticProvider\":{}}");
    char *pulled = write_many("{\"kind\":\"full\",\"items\":", "same", "}");
    CHECK(say_result("textDocument/diagnostic", pulled));
    free(pulled);
    tell_many(1, "same");
    CHECK(problem_count(server) == 0);
    fake_finish_work();
    CHECK(problem_count(server) == MANY);
    check_problem(server, 0, 4, 5, "same");
    check_problem(server, MANY - 1, 7 * (MANY - 1) + 4, 7 * (MANY - 1) + 5, "same");

    say_problems("file:///a%20b.c", 1, (const SaidProblem[]){{0}});
    CHECK(problem_count(server) == MANY);

    tell_many(1, "told");
    change(server, text, 0, 7, "new ");
    fake_finish_work();
    CHECK(problem_count(server) == 2 * (MANY - 1));
    check_problem(server, 0, 8, 9, "same");
    check_problem(server, 1, 8, 9, "told");

    tell_many(2, "told");
    change(server, text, 0, 0, "/");
    change(server, text, buffer_length(text), buffer_length(text), "/");
    fake_finish_work();
    CHECK(problem_count(server) == MANY + MANY - 1);

    tell_many(4, "late");
    say_problems("file:///a%20b.c", 4, (const SaidProblem[]){{0, 0, 3, 1, "last"}, {0}});
    fake_finish_work();
    CHECK(problem_count(server) == MANY);
    check_problem(server, 0, 0, 3, "last");

    tell_many(4, "gone");
    server_rest(server);
    fake_finish_work();
    CHECK(problem_count(server) == 0);
    server = server_open(server, "/a b.c", text);
    tell_many(5, "gone");
    server_close(server);
    fake_finish_work();
    buffer_free(text);
    fake_reset();
}

// What languages.toml says about a server is part of the first message.
static void test_start_settings(void) {
    static const struct {
        const char *path;
        const char *place;
        const char *value;
    } cases[] = {
        {"/a.yaml", "l10nPath", "/Swan/Servers/yaml-1/extension/dist/l10n"},
        {"/a.sh", "shellcheckPath", "/Swan/Servers/shellcheck-1/shellcheck-v1/shellcheck"},
        {"/a.c", NULL, NULL},
    };

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        Buffer *text = text_of("");
        Server *server = server_open(NULL, cases[i].path, text);
        Sent sent = take_sent();
        yyjson_val *options = at(sent_at(&sent, 0), "params.initializationOptions");
        CHECK(cases[i].place ? strstr(yyjson_get_str(yyjson_obj_get(options, cases[i].place)), cases[i].value) != NULL
                             : !options);
        free_sent(&sent);
        server_close(server);
        buffer_free(text);
        fake_reset();
    }

    // Rust files in no project have to be named when the server starts, so each gets its own.
    fake_file("/work/Cargo.toml", "");
    static const struct {
        const char *path;
        const char *lone;
        int started;
    } files[] = {
        {"/a.rs", "/a.rs", 1}, {"/b.rs", "/b.rs", 2}, {"/work/a.rs", NULL, 3}, {"/work/b.rs", NULL, 3}, {"/b.rs", "/b.rs", 4},
    };
    Buffer *rust = text_of("");
    Server *kept = NULL;

    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        kept = server_open(kept, files[i].path, rust);
        CHECK(server_fits(kept, files[i].path, rust) && fake.programs_started == files[i].started);

        if (i > 0 && files[i].started == files[i - 1].started) {
            continue;
        }

        Sent sent = take_sent();
        yyjson_val *lone = at(sent_at(&sent, sent.count - 1), "params.initializationOptions.detachedFiles");
        CHECK(yyjson_arr_size(lone) == (files[i].lone ? 1 : 0));
        CHECK(!files[i].lone || yyjson_equals_str(yyjson_arr_get(lone, 0), files[i].lone));
        free_sent(&sent);
    }

    CHECK(!server_fits(kept, "/a.rs", rust) && !server_fits(kept, "/work/a.rs", rust));
    server_close(kept);
    buffer_free(rust);
    fake_reset();

    // These servers have no suggestions for an editor without snippets.
    static const char *const paths[] = {"/a.css", "/a.html", "/a.c"};

    for (size_t i = 0; i < 3; i++) {
        Buffer *text = text_of("");
        Server *server = server_open(NULL, paths[i], text);
        Sent sent = take_sent();
        yyjson_val *item = at(sent_at(&sent, 0), "params.capabilities.textDocument.completion.completionItem");
        CHECK(yyjson_get_bool(yyjson_obj_get(item, "snippetSupport")) == (i < 2));
        free_sent(&sent);
        server_close(server);
        buffer_free(text);
        fake_reset();
    }

    Buffer *script = text_of("#!/bin/sh\n");
    Server *of_script = server_open(NULL, "/pre-push", script);
    Sent opened = take_sent();
    CHECK(server_exists("/pre-push", script) && server_fits(of_script, "/pre-push", script) && fake.programs_started == 1);
    free_sent(&opened);
    server_close(of_script);
    buffer_free(script);
    fake_reset();

    Buffer *text = text_of("");
    Server *server = server_open(NULL, "/a.tsx", text);
    begin_server("{\"textDocumentSync\":2}");
    Sent sent = take_sent();
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.languageId"), "typescriptreact"));
    free_sent(&sent);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static void test_problems(void) {
    Buffer *text = text_of("int \xF0\x9F\x98\x80 = one;\nint b = two;\n");
    Server *server = server_open(NULL, "/a b.c", text);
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
    Server *server = server_open(NULL, "/a.c", text);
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

    change(server, text, 6, 6, "in");
    char answer[2048];
    static const char items[] =
        "{\"isIncomplete\":true,\"items\":[{\"label\":\" print\",\"kind\":3,\"detail\":\"int\",\"textEdit\":{\"newText\":"
        "\"print\",\"range\":{\"start\":{\"line\":0,\"character\":4},\"end\":{\"line\":0,\"character\":6}}},"
        "\"additionalTextEdits\":[{\"newText\":\"x\",\"range\":{\"start\":{\"line\":0,\"character\":7},"
        "\"end\":{\"line\":0,\"character\":7}}}]},{\"label\":\"probe\",\"insertText\":\"probe()\"},{\"kind\":1},"
        "{\"label\":\"\\\"value\\\"\",\"insertTextFormat\":2,\"textEdit\":{\"newText\":\" = {${1:a$2}, ${3|b,c|}}\\\\$5$0\",\"range\":"
        "{\"start\":{\"line\":0,\"character\":6},\"end\":{\"line\":0,\"character\":6}}},\"additionalTextEdits\":[{\"newText\":"
        "\"\",\"range\":{\"start\":{\"line\":0,\"character\":3},\"end\":{\"line\":0,\"character\":6}}}]},"
        "{\"label\":\"far\",\"textEdit\":{\"newText\":\"\",\"range\":{\"start\":{\"line\":1,\"character\":0},"
        "\"end\":{\"line\":1,\"character\":0}}}}]}";
    snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":[]}", id - 1);
    say(answer);
    CHECK(answers == 0);
    snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":%s}", id, items);
    say(answer);
    const Suggestion *found = server_suggestions(server, &count, &incomplete);
    CHECK(answers == 1 && count == 3 && incomplete);
    CHECK(strcmp(found[0].label, "print") == 0 && strcmp(found[0].detail, "int") == 0 && found[0].kind == KIND_FUNCTION);
    TextEdit edit = server_edit_now(server, &found[0], 0);
    CHECK(edit.start == 4 && edit.end == 8);
    CHECK(found[0].edit_count == 2 && server_edit_now(server, &found[0], 1).start == 9);
    edit = server_edit_now(server, &found[1], 0);
    CHECK(edit.start == 4 && edit.end == 8 && strcmp(edit.text, "probe()") == 0);

    // Two edits meet at the cursor, and what was typed must be replaced only once. A snippet becomes plain text.
    edit = server_edit_now(server, &found[2], 0);
    CHECK(edit.start == 6 && edit.end == 8 && strcmp(edit.text, " = {a, b}$5") == 0);
    CHECK(found[2].select_start == 4 && found[2].select_end == 5);
    CHECK(found[1].select_start == strlen("probe()") && found[1].select_end == strlen("probe()"));
    edit = server_edit_now(server, &found[2], 1);
    CHECK(edit.start == 3 && edit.end == 6);
    change(server, text, 5, 8, "");
    edit = server_edit_now(server, &found[2], 0);
    CHECK(edit.start == 5 && edit.end == 5);
    edit = server_edit_now(server, &found[2], 1);
    CHECK(edit.start == 3 && edit.end == 5);
    change(server, text, 5, 5, "rin");

    CHECK(server_suggest(server, 8, 0, answered));
    server_suggestions(server, &count, &incomplete);
    CHECK(count == 3 && fake_program_end() && answers == 2);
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
    Server *server = server_open(NULL, "/a.c", text);
    begin_server("{\"textDocumentSync\":2,\"hoverProvider\":true}");
    CHECK(!server_define(server, "/a.c", 0, defined));
    server_close(server);
    server = server_open(NULL, "/a.c", text);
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

    snprintf(heard, sizeof heard, "silence");
    CHECK(server_define(server, "/a.c", 0, defined));
    change(server, text, 0, 1, "b");
    CHECK(say_result("textDocument/definition", place) && strcmp(heard, "silence") == 0);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static void test_project_roots(void) {
    static const char *const made[][2] = {
        {"/rust/Cargo.toml",
         "[workspace]\nmembers = [\"crates/*\", \"out/in\"]\nexclude = [\"crates/apart\", \"./out/\", 7]\n"},
        {"/rust/crates/a/Cargo.toml", "[package]\n"},
        {"/rust/crates/apart/Cargo.toml", "[package]\n"},
        {"/rust/crates/apart2/Cargo.toml", "[package]\n"},
        {"/rust/out/Cargo.toml", "[package]\n"},
        {"/rust/out/in/Cargo.toml", "[package]\n"},
        {"/rust/fuzz/Cargo.toml", "[package]\n[workspace]\n"},
        {"/rust/broken/Cargo.toml", "[workspace\n"},
        {"/home/Cargo.toml", "[package]\n"},
        {"/home/Cargo.lock", ""},
        {"/home/alone/Cargo.toml", "[package]\n"},
        {"/user/Cargo.toml", "[workspace]\n"},
        {"/user/.cargo/registry/a/Cargo.toml", "[package]\n"},
        {"/go/go.work", ""},
        {"/go/go.mod", ""},
        {"/go/a/go.mod", ""},
        {"/module/go.mod", ""},
        {"/module/tools/go.mod", ""},
        {"/web/package.json", ""},
        {"/web/tsconfig.json", ""},
        {"/web/apps/a/tsconfig.json", ""},
        {"/web/apps/b/package.json", ""},
    };
    static const struct {
        const char *path;
        const char *root;
    } cases[] = {
        {"/rust/build.rs", "/rust"},
        {"/rust/crates/a/src/a.rs", "/rust"},
        {"/rust/crates/apart/src/a.rs", "/rust/crates/apart"},
        {"/rust/crates/apart2/src/a.rs", "/rust"},
        {"/rust/out/a.rs", "/rust/out"},
        {"/rust/out/in/a.rs", "/rust"},
        {"/rust/fuzz/a.rs", "/rust/fuzz"},
        {"/rust/broken/a.rs", "/rust"},
        {"/home/alone/src/a.rs", "/home/alone"},
        {"/user/.cargo/registry/a/src/a.rs", "/user/.cargo/registry/a"},
        {"/lone/a.rs", "/lone"},
        {"/go/a/b/a.go", "/go"},
        {"/module/a.go", "/module"},
        {"/module/tools/a.go", "/module/tools"},
        {"/web/apps/a/src/a.ts", "/web/apps/a"},
        {"/web/apps/b/src/a.ts", "/web/apps/b"},
        {"/web/apps/c/a.ts", "/web"},
    };
    Buffer *text = text_of("");

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        for (size_t j = 0; j < sizeof made / sizeof *made; j++) {
            fake_file(made[j][0], made[j][1]);
        }

        Server *server = server_open(NULL, cases[i].path, text);

        if (strcmp(fake.program_folder, cases[i].root) != 0) {
            fprintf(stderr, "%s is in %s, and not in %s\n", cases[i].path, fake.program_folder, cases[i].root);
            exit(1);
        }

        server_close(server);
        fake_reset();
    }

    buffer_free(text);
}

static void test_there_and_back(void) {
    fake_file("/work/Cargo.toml", "[workspace]\nmembers = [\"a\", \"b\"]\n");
    fake_file("/work/a/Cargo.toml", "[package]\n");
    fake_file("/work/b/Cargo.toml", "[package]\n");
    fake_file("/registry/c/Cargo.toml", "[package]\n");
    Buffer *text = text_of("");
    Server *server = server_open(NULL, "/work/a/a.rs", text);
    begin_server("{\"textDocumentSync\":2,\"definitionProvider\":true}");
    server = server_open(server, "/work/b/b.rs", text);
    server = server_open(server, "/work/a/a.rs", text);
    CHECK(fake.programs_started == 1);

    // Only the server of the project knows how it uses what a definition led to.
    CHECK(!server_fits(server, "/registry/c/c.rs", text));
    CHECK(server_define(server, "/work/a/a.rs", 0, defined));
    CHECK(say_result("textDocument/definition", "{\"uri\":\"file:///registry/c/c.rs\"}"));
    CHECK(server_fits(server, "/registry/c/c.rs", text) && !server_fits(server, "/registry/c/d.rs", text));
    server = server_open(server, "/registry/c/c.rs", text);
    CHECK(server_find_link(server, "/registry/c/c.rs", 0, defined));
    CHECK(say_result("textDocument/definition", "{\"uri\":\"file:///registry/c/d.rs\"}"));
    server = server_open(server, "/registry/c/d.rs", text);
    server = server_open(server, "/registry/c/c.rs", text);
    server = server_open(server, "/work/a/a.rs", text);
    CHECK(fake.programs_started == 1);

    server = server_open(server, "/registry/c/e.rs", text);
    CHECK(fake.programs_started == 2 && strcmp(fake.program_folder, "/registry/c") == 0);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static void test_uses(void) {
    static const char method[] = "textDocument/documentHighlight";
    static const char uses[] = "[{\"range\":{\"start\":{\"line\":1,\"character\":2},\"end\":{\"line\":1,\"character\":3}}},"
                               "{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":0,\"character\":1}}},"
                               "{\"range\":{\"start\":{\"line\":1,\"character\":0},\"end\":{\"line\":0,\"character\":0}}},{},7]";
    Buffer *text = text_of("a;\n  a;\n");
    Server *server = server_open(NULL, "/a.c", text);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses) && !server_find_uses(server, "/b.c", 0, found_uses));
    begin_server("{\"textDocumentSync\":2,\"documentHighlightProvider\":{}}");
    CHECK(say_result(method, uses) && strcmp(heard, "2 uses 0-1 5-6") == 0);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses) && say_result(method, "null") && strcmp(heard, "0 uses") == 0);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses));
    change(server, text, 0, 1, "b");
    CHECK(say_result(method, uses) && strcmp(heard, "0 uses") == 0);
    server_close(server);

    server = server_open(NULL, "/a.c", text);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses));
    change(server, text, 0, 1, "a");
    begin_server("{\"textDocumentSync\":2,\"documentHighlightProvider\":true}");
    CHECK(!say_result(method, uses));
    server_close(server);
    server = server_open(NULL, "/a.c", text);
    CHECK(server_find_uses(server, "/a.c", 0, found_uses));
    begin_server("{\"textDocumentSync\":2}");
    CHECK(!say_result(method, uses) && !server_find_uses(server, "/a.c", 0, found_uses));
    server_close(server);
    CHECK(!server_find_uses(NULL, "/a.c", 0, found_uses));
    buffer_free(text);
    fake_reset();
}

static void found_references(ReferenceList list, bool private) {
    size_t length = (size_t)snprintf(heard, sizeof heard, "%s%zu:", private ? "private " : "", list.count);

    for (size_t i = 0; i < list.count; i++) {
        const Reference *place = &list.places[i];
        length += (size_t)snprintf(heard + length, sizeof heard - length, " %s%s:%zu:%zu", place->path,
                                   place->declaration ? "!" : "", place->start.line, place->start.unit);
    }

    free_references(&list);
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
    Server *server = server_open(NULL, "/one/a.c", text);
    CHECK(server_has_project(server) && !server_wants_headers(server) && !server_wants_headers(NULL));
    server_close(server);
    server = server_open(NULL, "/a.c", text);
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

        fake_finish_work();
        CHECK(strcmp(heard, symbols[i][1]) == 0);
    }

    *heard = 0;
    CHECK(server_find_references(server, "/a.c", 0, found_references) && say_result("textDocument/references", uses));
    change(server, text, 0, 1, "b");
    CHECK(server_find_references(server, "/a.c", 0, found_references) && say_result("textDocument/references", uses));
    CHECK(*heard == 0);
    server_close(server);
    server = server_open(NULL, "/a.c", text);
    begin_server("{\"textDocumentSync\":2}");
    CHECK(!server_find_references(server, "/a.c", 0, found_references));
    server_close(server);
    CHECK(!server_find_references(NULL, "/a.c", 0, found_references));
    buffer_free(text);
    fake_reset();
}

static void count_references(ReferenceList list, bool private) {
    size_t length = strlen(heard);
    snprintf(heard + length, sizeof heard - length, " %zu in %zu", list.count, list.path_count);
    free_references(&list);
}

static void test_large_answers(void) {
    enum { COUNT = 5000 };
    static const char offers[] = "{\"textDocumentSync\":2,\"referencesProvider\":{},\"hoverProvider\":true}";
    size_t size = COUNT * 128;
    char *uses = malloc(size);
    size_t length = 0;

    for (int i = 0; i < COUNT; i++) {
        length += (size_t)snprintf(uses + length, size - length,
                                   "%s{\"uri\":\"file:///b.c\",\"range\":{\"start\":{\"line\":%d,\"character\":0},"
                                   "\"end\":{\"line\":%d,\"character\":1}}}%s",
                                   i ? "," : "[", i, i, i == COUNT - 1 ? "]" : "");
    }

    Buffer *text = text_of("a;\n");

    for (int step = 0; step < 7; step++) {
        // In the last steps, both answers were read, and only have to be put in order.
        bool was_read = step > 3;
        int stop = was_read ? step - 3 : step;
        Server *server = server_open(NULL, "/a.c", text);
        begin_server(offers);
        Sent sent = take_sent();
        free_sent(&sent);
        *heard = 0;
        CHECK(server_find_references(server, "/a.c", 0, count_references));
        sent = take_sent();
        int first = request_id(sent_at(&sent, 1));
        free_sent(&sent);
        CHECK(server_describe(server, "/a.c", 0, described));

        for (int i = 0; i < 2; i++) {
            char *answer = malloc(length + 64);
            snprintf(answer, length + 64, "{\"id\":%d,\"result\":%s}", first + i, uses);
            say(answer);
            free(answer);
        }

        CHECK(say_result("textDocument/hover", "{\"contents\":\"late\"}") && *heard == 0);

        CHECK(!was_read || (fake_finish_one() && fake_finish_one() && strcmp(heard, "late") == 0));

        if (stop == 1) {
            change(server, text, 0, 1, was_read ? "c" : "b");
        } else if (stop == 2) {
            fake_program_end();
        } else if (stop == 3) {
            server_close(server);
        }

        fake_finish_work();
        CHECK(strcmp(heard, was_read ? "late" : stop ? "" : "late 5000 in 1") == 0);

        if (stop < 3) {
            server_close(server);
        }
    }

    buffer_free(text);
    free(uses);
    fake_reset();
}

static int loads;
static SearchState search_state;
static bool index_is_off;
static bool loading_fails;

static char *load(const char *path, size_t *length, FileStamp *stamp) {
    loads++;

    if (loading_fails) {
        return NULL;
    }

    *length = 2;
    *stamp = strncmp(path, "/f", 2) == 0 ? (FileStamp){.size = 2} : platform_stamp(path);

    return strdup("a;");
}

static void searched(ReferenceList list, SearchState state) {
    found_references(list, false);
    search_state = state;
}

typedef struct {
    size_t indexed;
    size_t opened;
    size_t closed;
    size_t asked; // Swan asks the server twice for each question.
    int questions[2];
    char last[32];
} Told;

// clangd asks for the progress first, as soon as it hears of new files.
static void index_starts(void) {
    if (!index_is_off) {
        say("{\"id\":1,\"method\":\"window/workDoneProgress/create\",\"params\":{\"token\":\"backgroundIndexProgress\"}}");
    }
}

static void index_says(const char *kind) {
    char message[256];
    snprintf(message, sizeof message, "{\"method\":\"$/progress\",\"params\":{\"token\":\"backgroundIndexProgress\","
             "\"value\":{\"kind\":\"%s\"}}}", kind);
    say(message);
    fake_finish_work();
}

static void answer_fence(int fence) {
    char answer[64];
    snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":[]}", fence);
    say(answer);
}

// Answers what Swan asks to know which work of the index is its own.
static Told hear(void) {
    Told told = {0};
    fake_finish_work();
    Sent sent = take_sent();
    int fence = 0;

    for (size_t i = 0; i < sent.count; i++) {
        yyjson_val *message = sent_at(&sent, i);
        told.indexed += yyjson_obj_size(at(message, "params.settings.compilationDatabaseChanges"));
        told.closed += is_call(message, "textDocument/didClose");

        if (is_call(message, "textDocument/references")) {
            told.questions[told.asked++ % 2] = request_id(message);
        }

        fence = is_call(message, "workspace/symbol") ? request_id(message) : fence;

        if (is_call(message, "textDocument/didOpen")) {
            told.opened++;
            snprintf(told.last, sizeof told.last, "%s", yyjson_get_str(at(message, "params.textDocument.uri")));
        }
    }

    // Each file that is opened comes with its own options, which must not count here.
    told.indexed -= fence ? told.opened : told.indexed;
    free_sent(&sent);

    if (fence) {
        index_starts();
        answer_fence(fence);
    }

    return told;
}

// As when the index has nothing left to do.
static void hear_early(void) {
    index_is_off = true;
    hear();
    index_is_off = false;
}

static void has_read(const char *uri) {
    static const SaidProblem none[] = {{0}};
    say_problems(uri, 1, none);
}

static const char some_place[] = "[{\"uri\":\"file:///b.c\",\"range\":{\"start\":{\"line\":0,\"character\":0},"
                                 "\"end\":{\"line\":0,\"character\":1}}}]";

static void answer_heard(Told told) {
    for (int i = 0; i < 2 && told.asked > 0; i++) {
        char answer[512];
        snprintf(answer, sizeof answer, "{\"id\":%d,\"result\":%s}", told.questions[i], some_place);
        say(answer);
    }

    fake_finish_work();
}

static bool answer_with(SearchState state) {
    fake_finish_work();
    *heard = 0;
    bool asked = say_references(some_place, some_place, false);

    return asked && strcmp(heard, "1: /b.c:0:0") == 0 && search_state == state;
}

static ServerFile *many_files(size_t count, FileStamp stamp) {
    ServerFile *files = calloc(count, sizeof *files);

    for (size_t i = 0; i < count; i++) {
        char *path = malloc(16);
        snprintf(path, 16, "/f%03zu.c", i);
        files[i] = (ServerFile){path, stamp};
        fake_file(path, "a;");
    }

    return files;
}

static void free_files(ServerFile *files, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free((char *)files[i].path);
    }

    free(files);
}

static const char old_place[] = "[{\"uri\":\"file:///real/b.c\",\"range\":{\"start\":{\"line\":0,\"character\":0},"
                                "\"end\":{\"line\":0,\"character\":1}}}]";

// The search doesn't find the name in the file, but the server still has a text with it.
static void find_old_place(Server *server) {
    static const ReferenceSearch by = {load, searched};
    CHECK(server_search_references(server, "/real/a.c", 0, by) && server_search_in(server, NULL, 0, false));
    fake_finish_work();
    *heard = 0;
    CHECK(say_references(old_place, old_place, false));
}

static void check_old_place(Server *server, const char *uri) {
    find_old_place(server);
    CHECK(strcmp(heard, "") == 0);
    Told told = hear();
    CHECK(told.opened == 1 && strcmp(told.last, uri) == 0);
    has_read(uri);
    fake_finish_work();
    CHECK(say_references(old_place, old_place, false) && strcmp(heard, "1: /real/b.c:0:0") == 0);
    CHECK(search_state == SEARCH_DONE);
}

static void test_searching_old_text(void) {
    static const char offers[] = "{\"textDocumentSync\":2,\"referencesProvider\":{}}";
    static const char *const names[] = {"/real/b.c", "/link/b.c"};

    for (int i = 0; i < 2; i++) {
        char uri[32];
        snprintf(uri, sizeof uri, "file://%s", names[i]);
        fake_file("/real/a.c", "a;");
        fake_file("/real/b.c", "a;");
        fake_folder_link("/link", "/real");
        Buffer *text = text_of("a;\n");
        Server *server = server_open(NULL, names[i], text);
        begin_server(offers);
        CHECK(server_open(server, "/real/a.c", text) == server);
        hear();
        check_old_place(server, uri);
        find_old_place(server);
        CHECK(strcmp(heard, "1: /real/b.c:0:0") == 0 && search_state == SEARCH_DONE);

        for (int loaded = 0; loaded < 2; loaded++) {
            fake_file("/real/b.c", loaded ? "changed again;" : "changed;");
            find_old_place(server);

            if (loaded) {
                CHECK(hear().opened == 1);
            }

            server_forget_definition(server);
            hear();
            check_old_place(server, uri);
        }

        fake_file("/real/b.c", "silent;");
        find_old_place(server);
        CHECK(hear().opened == 1);
        fake_wait(30);
        CHECK(server_hurry_search(server));
        fake_finish_work();
        CHECK(say_references(old_place, old_place, false) && search_state == SEARCH_GAVE_UP);

        CHECK(server_open(server, names[i], text) == server);
        fake_program_end();
        begin_server(offers);
        CHECK(server_open(server, "/real/a.c", text) == server);
        hear();
        loading_fails = true;
        find_old_place(server);
        fake_finish_work();
        CHECK(say_references(old_place, old_place, false) && search_state == SEARCH_GAVE_UP);
        loading_fails = false;
        platform_delete("/real/b.c");
        find_old_place(server);
        CHECK(strcmp(heard, "0:") == 0 && search_state == SEARCH_DONE);
        server_close(server);
        buffer_free(text);
        fake_reset();
    }
}

static void test_searching_after_link(void) {
    fake_file("/real/a.c", "a;");
    fake_file("/real/b.c", "a;");
    fake_folder_link("/link", "/real");
    Buffer *text = text_of("a;\n");
    Server *server = server_open(NULL, "/link/b.c", text);
    begin_server("{\"textDocumentSync\":2,\"referencesProvider\":{}}");
    CHECK(server_open(server, "/real/a.c", text) == server);
    hear();
    fake_remove_folder_links();
    fake_file("/link/b.c", "other;");
    check_old_place(server, "file:///link/b.c");
    find_old_place(server);
    CHECK(strcmp(heard, "1: /real/b.c:0:0") == 0 && search_state == SEARCH_DONE);
    server_close(server);
    buffer_free(text);
    fake_reset();
}

static void test_searching(void) {
    static const char offers[] = "{\"textDocumentSync\":2,\"referencesProvider\":{}}";
    static const ReferenceSearch by = {load, searched};
    enum { FILES = 250, WINDOW = 8 };
    const FileStamp old = {.size = 1};
    const FileStamp new = {.size = 2};
    ServerFile *files = many_files(FILES, old);
    ServerFile *changed = many_files(FILES, new);
    Buffer *text = text_of("a;\n");
    Server *server = server_open(NULL, "/a.c", text);
    CHECK(!server_search_references(server, "/a.c", 0, by) && !server_search_in(server, files, 1, false));
    CHECK(!server_hurry_search(server) && !server_hurry_search(NULL) && !server_search_in(NULL, files, 1, false));
    begin_server(offers);
    hear();

    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, files, FILES, true));
    Told told = hear();
    CHECK(told.indexed > 0 && told.indexed < FILES && told.opened == 0 && told.asked == 0);
    size_t indexed = told.indexed;
    index_says("report");
    CHECK(server_hurry_search(server) && answer_with(SEARCH_GOES_ON));

    for (int i = 0; i < FILES && indexed < FILES; i++) {
        index_says("end");
        told = hear();
        indexed += told.indexed;
        CHECK(told.indexed > 0 && told.asked == 0);
    }

    CHECK(indexed == FILES);
    index_says("end");
    CHECK(answer_with(SEARCH_GOES_ON) && server_search_in(server, NULL, 0, false) && answer_with(SEARCH_DONE));
    CHECK(!server_hurry_search(server) && !server_search_in(server, files, 1, false) && loads == 0);

    // The index would miss a change, so only the changed files are opened, few at once.
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, files, FILES, false));
    CHECK(answer_with(SEARCH_DONE));
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, changed, 20, false));
    told = hear();
    CHECK(told.opened == WINDOW && told.indexed == 0 && told.closed == 0);

    for (int i = 0; i < 20; i++) {
        char uri[32];
        CHECK(!say_references("[]", "[]", false));
        snprintf(uri, sizeof uri, "file:///f%03d.c", i);
        has_read(uri);

        if (i < 19) {
            told = hear();
            CHECK(told.closed == 1 && told.opened == (i < 20 - WINDOW) && told.asked == 0);
        }
    }

    CHECK(loads == 20 && answer_with(SEARCH_DONE));

    ServerFile silent[] = {{"/f030.c", new}, {"/f031.c", new}};
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, silent, 2, false));
    CHECK(server_hurry_search(server) && answer_with(SEARCH_GOES_ON));
    has_read("file:///f031.c");
    CHECK(hear().closed == 1);
    fake_wait(30);
    CHECK(server_hurry_search(server) && answer_with(SEARCH_GAVE_UP) && !server_hurry_search(server));
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, silent, 2, false));
    told = hear();
    CHECK(told.opened == 1 && strcmp(told.last, "file:///f030.c") == 0);
    server_forget_definition(server);
    CHECK(hear().closed == 1 && !server_hurry_search(server));

    ServerFile unreadable[] = {{"/f050.c", new}};
    loading_fails = true;
    platform_delete("/f050.c");
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, unreadable, 1, false));
    CHECK(hear().opened == 1);
    has_read("file:///f050.c");
    CHECK(answer_with(SEARCH_DONE));
    fake_file("/f050.c", "a;");
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, unreadable, 1, false));
    CHECK(answer_with(SEARCH_GAVE_UP));

    // The server can still name a file that is gone. It has the text of the open one, which isn't on the disk either.
    static const char places[] = "[{\"uri\":\"file:///a.c\",\"range\":{\"start\":{\"line\":0,\"character\":0},"
                                 "\"end\":{\"line\":0,\"character\":1}}},"
                                 "{\"uri\":\"file:///gone.c\",\"range\":{\"start\":{\"line\":0,\"character\":0},"
                                 "\"end\":{\"line\":0,\"character\":1}}}]";
    ServerFile gone[] = {{"/gone.c", new}};

    for (int i = 0; i < 2; i++) {
        CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, gone, 1, false));

        if (i == 0) {
            hear();
            index_says("end");
        } else {
            server_rest(server);
            hear();
            has_read("file:///gone.c");
            fake_finish_work();
        }

        *heard = 0;
        CHECK(say_references(places, places, false) && strcmp(heard, "1: /a.c:0:0") == 0);
        CHECK(search_state == SEARCH_DONE);
    }

    CHECK(server_open(server, "/a.c", text) == server);
    hear();

    // The index says nothing about a file that it can't read.
    static ServerFile hidden[][2] = {{{"/a1.c", {.file = 1}}, {"/unreadable.c", {.file = 1}}},
                                     {{"/a2.c", {.file = 1}}, {"/in/locked.c", {.file = 1}}},
                                     {{"/a3.c", {.file = 1}}, {"/moved.c", {.file = 1}}}};

    for (int i = 0; i < 3; i++) {
        const char *path = hidden[i][1].path;
        fake_file(hidden[i][0].path, "a;");
        CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, hidden[i], 2, false));
        fake_file(i < 2 ? path : "/elsewhere.c", "a;");
        fake.unreadable = i == 0 ? path : NULL;
        fake.locked = i == 1 ? "/in" : NULL;
        CHECK(hear().indexed == 2);
        index_says("end");

        if (i == 2) {
            hear();
            has_read("file:///moved.c");
        }

        CHECK(answer_with(i < 2 ? SEARCH_GAVE_UP : SEARCH_DONE));
        fake.unreadable = NULL;
        fake.locked = NULL;
        fake_file(path, "a;");
        loading_fails = false;
        CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, hidden[i], 2, false));
        told = hear();
        CHECK(told.opened == 1 && told.indexed == 0 && strcmp(told.last + strlen("file://"), path) == 0);
        has_read(told.last);
        CHECK(answer_with(SEARCH_DONE));
        loading_fails = true;
    }

    loading_fails = false;

    ServerFile next[] = {{"/f040.c", new}};
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, next, 1, false));
    hear();
    server_rest(server);
    CHECK(hear().closed == 0);
    has_read("file:///f040.c");
    CHECK(answer_with(SEARCH_DONE));
    CHECK(server_open(server, "/a.c", text) == server);
    hear();
    next[0].path = "/f041.c";
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, next, 1, false));
    hear();
    change(server, text, 0, 1, "b");
    CHECK(hear().closed == 1 && !server_hurry_search(server));
    server_close(server);

    index_is_off = true;
    server = server_open(NULL, "/a.c", text);
    begin_server(offers);
    hear();
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, files, 3, false));
    told = hear();
    CHECK(told.indexed == 3 && server_hurry_search(server));
    CHECK(answer_with(SEARCH_GOES_ON));
    fake_wait(30);
    CHECK(server_hurry_search(server));
    told = hear();
    CHECK(told.opened == 3);
    answer_heard(told);

    for (int i = 0; i < 3; i++) {
        char uri[32];
        snprintf(uri, sizeof uri, "file:///f%03d.c", i);
        has_read(uri);
    }

    CHECK(answer_with(SEARCH_DONE));
    server_close(server);
    index_is_off = false;

    // A server that is only slow gets the next files again.
    server = server_open(NULL, "/a.c", text);
    begin_server(offers);
    hear();
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, files, 1, true));
    CHECK(hear().indexed == 1);
    index_says("report");
    fake_wait(30);
    CHECK(server_hurry_search(server));
    told = hear();
    CHECK(told.opened == 1);
    answer_heard(told);
    has_read("file:///f000.c");
    CHECK(answer_with(SEARCH_GOES_ON));
    CHECK(server_search_in(server, files + 1, 1, false));
    told = hear();
    CHECK(told.indexed == 1 && told.opened == 0);

    // The index can be done before it answers what was asked after the files.
    index_says("end");
    CHECK(answer_with(SEARCH_DONE));
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, files + 2, 1, false));
    index_starts();
    index_says("begin");
    index_says("end");
    hear_early();
    CHECK(answer_with(SEARCH_DONE));

    // With other options, the index wouldn't read them again.
    server_use_headers(server, (const char *const[]){"-I/in"}, 1);
    hear();
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, files, 3, false));
    told = hear();
    CHECK(told.opened == 3 && told.indexed == 0);

    server_forget_definition(server);
    hear();
    fake_file("/b.c", "a;");
    ServerFile moving[] = {{"/b.c", platform_stamp("/b.c")}};
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, moving, 1, false));
    CHECK(hear().indexed == 1);
    index_says("end");
    fake_file("/b.c", "\na;");
    *heard = 0;
    CHECK(say_references(some_place, some_place, false) && strcmp(heard, "") == 0);
    told = hear();
    CHECK(told.opened == 1 && strcmp(told.last, "file:///b.c") == 0);
    has_read("file:///b.c");
    CHECK(answer_with(SEARCH_DONE));

    // Another project can come while the index still reads for the last search.
    CHECK(server_search_references(server, "/a.c", 0, by) && server_search_in(server, files + 3, 40, false));
    CHECK(hear().indexed == 40);
    server = server_open(server, "/other/a.c", text);
    server_read_ahead(server, changed + 150, 40);
    told = hear();
    CHECK(told.indexed >= 80);
    index_says("end");
    CHECK(server_search_references(server, "/other/a.c", 0, by) && server_search_in(server, changed + 150, 40, false));
    CHECK(answer_with(SEARCH_DONE));

    // Work in the background can end after the search, and after the server.
    CHECK(server_search_references(server, "/other/a.c", 0, by) && server_search_in(server, files + 150, 9, false));
    server_forget_definition(server);
    CHECK(hear().opened == 0);
    CHECK(server_search_references(server, "/other/a.c", 0, by) && server_search_in(server, files + 100, 9, false));
    CHECK(hear().indexed == 9);
    fake.busy = true;
    index_says("end");
    CHECK(server_search_in(server, files + 160, 9, false));
    server_close(server);
    fake.busy = false;
    fake_finish_work();
    free_files(files, FILES);
    free_files(changed, FILES);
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
    Server *server = server_open(NULL, "/one/a.c", text);
    CHECK(server_exists("/a.c", text) && !server_exists("/a.c", large));
    CHECK(!server_exists("/notes.txt", text) && !server_exists(NULL, text));
    CHECK(server_fits(server, "/one/b.c", text) && server_fits(server, "/system/stdio.h", text));
    CHECK(!server_fits(server, "/two/b.c", text) && !server_fits(server, "/one/b.c", large));
    CHECK(!server_fits(server, "/one/notes.txt", text) && !server_fits(NULL, "/one/b.c", text));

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

    server = server_open(server, "/one/a.c", text);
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
    static const char *const names[] = {"print", "sprint", "PRINT_ALL", "makePrint", "to_print", "pint", "zero",
                                        "\"quoted\""};
    enum { COUNT = sizeof names / sizeof *names };
    Suggestion suggestions[COUNT];
    SuggestionList list = {0};
    char order[256] = "";

    for (size_t i = 0; i < COUNT; i++) {
        suggestions[i] = (Suggestion){.filter = names[i], .order = "same"};
    }

    suggestions_filter(&list, suggestions, COUNT, typed, strlen(typed), 10);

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
    check_order("q", "\"quoted\" ");
    check_order("x", "");
    check_order("", "print sprint PRINT_ALL makePrint to_print pint zero \"quoted\" ");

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
    Server *server = server_open(NULL, "/a.c", text);
    CHECK(server);
    buffer_replace(text, 0, 0, "y", 1);
    server_update(server, text);
    server_saved(server);
    fake.programs_missing = false;

    server = server_open(server, "/b.c", text);
    CHECK(fake.programs_started == 1 && strcmp(fake.program_folder, "/") == 0);
    begin_server("{\"textDocumentSync\":1}");
    CHECK(fake_program_end() && fake.programs_started == 2);
    buffer_replace(text, 0, 0, "z", 1);
    server_update(server, text);
    begin_server("{\"textDocumentSync\":1}");
    Sent sent = take_sent();
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.text"), "zyx"));
    free_sent(&sent);
    CHECK(fake_program_end() && fake_program_end() && !fake_program_end() && fake.programs_started == 3);
    server_update(server, text);
    server_close(server);

    server = server_open(NULL, "/a.c", text);
    CHECK(fake_program_write("Not a message\r\n\r\n", 17) == false);
    server_close(server);
    server = server_open(NULL, "/a.c", text);
    say("{\"id\":1,\"error\":{\"code\":1,\"message\":\"no\"}}");
    size_t length;
    CHECK(!fake_program_read(&length));
    server_close(server);
    buffer_free(text);
    fake_reset();
}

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
                                         "\r", "\xFF", "\xC3", "\xA6", "e\xCC\x81"};
    uint64_t random = seed * 7919 + 1;
    Buffer *text = text_of("one\ntwo\n");
    Buffer *copy = text_of("one\ntwo\n");
    Server *server = server_open(NULL, "/a.c", text);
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

        for (size_t j = 0; j < size; j++) {
            CHECK(got[j] != '\r' || (j + 1 < size && got[j + 1] == '\n'));
        }

        free(wanted);
        free(got);
    }

    server_close(server);
    buffer_free(text);
    buffer_free(copy);
    fake_reset();
}

int main(int count, char **arguments) {
    uint64_t first = count > 1 ? strtoull(arguments[1], NULL, 10) : 0;
    uint64_t rounds = count > 2 ? strtoull(arguments[2], NULL, 10) : 20;
    use_languages("build/home");

    if (first == 0) {
        test_inbox();
        test_positions();
        test_position_before_split_character();
        test_conversation();
        test_problems();
        test_pulled_problems();
        test_told_and_pulled();
        test_many_problems();
        test_start_settings();
        test_suggestions();
        test_filter();
        test_questions();
        test_project_roots();
        test_there_and_back();
            test_trouble();
        test_uses();
        test_references();
        test_large_answers();
        test_searching();
        test_searching_old_text();
        test_searching_after_link();
    test_resting();
    }

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        test_edits(seed);
        test_long_lines(seed);
    }

    printf("server: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
