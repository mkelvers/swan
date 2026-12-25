#include "examples.h"

#include "fake_server.h"
#include "server/messages.h"
#include "server/positions.h"
#include "server/server.h"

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
}

static void test_conversation(void) {
    Buffer *text = text_of("int a;\n");
    Server *server = server_open(NULL, "/work/my code/a.c", text);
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

    // A file next to it keeps the program, and one elsewhere gets a new one.
    server = server_open(server, "/work/my code/b.c", text);
    CHECK(fake.programs_started == 1);
    sent = take_sent();
    CHECK(sent.count == 2 && is_call(sent_at(&sent, 0), "textDocument/didClose"));
    CHECK(yyjson_equals_str(at(sent_at(&sent, 1), "params.textDocument.uri"), "file:///work/my%20code/b.c"));
    free_sent(&sent);
    server = server_open(server, "/elsewhere/c.c", text);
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

static void check_problem(const Server *server, size_t index, size_t start, size_t end, const char *message) {
    size_t count;
    const Problem *problems = server_problems(server, &count);
    CHECK(index < count);
    CHECK(problems[index].start == start && problems[index].end == end);
    CHECK(strcmp(problems[index].message, message) == 0);
}

static void test_problems(void) {
    Buffer *text = text_of("int \xF0\x9F\x98\x80 = one;\nint b = two;\n");
    Server *server = server_open(NULL, "/a b.c", text);
    begin_server("{\"textDocumentSync\":2}");
    size_t count;
    server_problems(server, &count);
    CHECK(count == 0);
    const SaidProblem none[] = {{0}};
    const SaidProblem two[] = {{1, 8, 11, 2, "second"}, {0, 9, 12, 1, "first"}, {0}};
    const SaidProblem far[] = {{99, 0, 5, 1, "far"}, {0}};
    say_problems("file:///a%20b.c", 1, two);
    server_problems(server, &count);
    CHECK(count == 2);
    check_problem(server, 0, 11, 14, "first");
    check_problem(server, 1, 24, 27, "second");
    CHECK(server_problems(server, &count)[0].severity == PROBLEM_ERROR);
    CHECK(server_problems(server, &count)[1].severity == PROBLEM_WARNING);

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
    server_problems(server, &count);
    CHECK(count == 2);
    change(server, text, 12, 18, "");
    check_problem(server, 0, 20, 23, "second");
    say_problems("file:///a b.c", 5, far);
    check_problem(server, 0, buffer_length(text), buffer_length(text), "far");
    CHECK(fake_program_end());
    server_problems(server, &count);
    CHECK(count == 0);
    server_close(server);
    buffer_free(text);
    fake_reset();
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

    // The next file tries again.
    server = server_open(server, "/b.c", text);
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
        test_conversation();
        test_problems();
        test_trouble();
    }

    for (uint64_t seed = first; seed < first + rounds; seed++) {
        test_edits(seed);
    }

    printf("server: passed, seeds %llu to %llu\n", (unsigned long long)first, (unsigned long long)(first + rounds - 1));
}
