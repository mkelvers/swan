#include "fetch.h"

#include "editor/text/allocate.h"
#include "editor/text/unicode.h"
#include "platform/platform.h"

#include <string.h>
#include <time.h>
#include <yyjson.h>

typedef struct {
    int status; // 0 if no website answered.
    const char *url; // Where the last redirect led.
    const char *retry_after;
    const char *requests_left;
    const char *requests_again;
    const char *problem;
} Outcome;
#define OUTCOME "%{http_code}\n%{url_effective}\n%header{retry-after}\n%header{x-ratelimit-remaining}\n" \
                "%header{x-ratelimit-reset}\n%{errormsg}"

static char *next_line(char **text) {
    char *line = *text;
    *text += strcspn(line, "\n");

    if (**text) {
        *(*text)++ = 0;
    }

    return line;
}

static Outcome read_outcome(char *text) {
    Outcome outcome = {.status = atoi(next_line(&text))};
    outcome.url = next_line(&text);
    outcome.retry_after = next_line(&text);
    outcome.requests_left = next_line(&text);
    outcome.requests_again = next_line(&text);
    outcome.problem = text;

    return outcome;
}

static char *on_one_line(const char *text, size_t length) {
    enum { LIMIT = 500 };
    static const char cut[] = "…";
    char *repaired = unicode_repair(text, length, &length);
    const char *from = repaired ? repaired : text;
    char *line = allocate(length + sizeof cut);
    size_t size = 0;

    for (size_t i = 0, step; i < length; i += step) {
        uint32_t point = unicode_decode(from + i, length - i, &step);

        if (point > ' ' && (point < 0x7F || point > 0x9F)) {
            memcpy(line + size, from + i, step);
            size += step;
        } else if (size > 0 && line[size - 1] != ' ') {
            line[size++] = ' ';
        }
    }

    size -= size > 0 && line[size - 1] == ' ';
    line[size] = 0;

    if (size > LIMIT) {
        size = LIMIT;

        while (((unsigned char)line[size] & 0xC0) == 0x80) {
            size--;
        }

        memcpy(line + size, cut, sizeof cut);
    }

    free(repaired);

    return line;
}

// GitHub, npm and Open VSX answer with JSON, and Go's proxy with plain text. Returns NULL for a page made for a browser.
static char *message_in(const char *body, size_t length) {
    yyjson_doc *document = yyjson_read(body, length, 0);
    yyjson_val *root = yyjson_doc_get_root(document);
    yyjson_val *message = yyjson_is_str(root) ? root : yyjson_obj_get(root, "message");
    message = yyjson_is_str(message) ? message : yyjson_obj_get(root, "error");
    const char *text = yyjson_get_str(message);
    char *line = text ? on_one_line(text, yyjson_get_len(message)) : on_one_line(body, length);
    yyjson_doc_free(document);

    if (!*line || (!text && *line == '<')) {
        free(line);
        return NULL;
    }

    return line;
}

static char *read_message(const char *file) {
    enum { LARGEST = 1 << 20 };
    char *body;
    size_t length;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (platform_stamp(file).size > LARGEST || !platform_read(file, &body, &length, &stamp, error)) {
        return NULL;
    }

    char *message = message_in(body, length);
    free(body);

    return message;
}

// As “ until 21:43”, or empty if the website doesn't say when.
static void say_until(char until[32], const Outcome *outcome) {
    const long long day = 24 * 60 * 60;
    long long now = (long long)time(NULL);
    bool limited = outcome->status == 403 || outcome->status == 429 || outcome->status == 503;
    bool used_up = strcmp(outcome->requests_left, "0") == 0;
    long long wait = strtoll(outcome->retry_after, NULL, 10);
    long long again = strtoll(outcome->requests_again, NULL, 10);
    long long seconds = wait > 0 ? wait : used_up && again > now ? again - now : 0;
    // A minute that is rounded down would be too early.
    time_t end = (time_t)(now + (seconds < day ? seconds : 0) + 59);
    const struct tm *local = limited && seconds > 0 && seconds < day ? localtime(&end) : NULL;

    if (!local || strftime(until, 32, " until %H:%M", local) == 0) {
        *until = 0;
    }
}

static const char *host_of(const char *url, int *length) {
    const char *start = strstr(url, "://");
    start = start ? start + 3 : url;
    *length = (int)strcspn(start, "/?#");
    const char *password_end = memchr(start, '@', (size_t)*length);

    if (password_end) {
        *length -= (int)(password_end + 1 - start);
        start = password_end + 1;
    }

    return start;
}

static char *describe_refusal(const Outcome *outcome, const char *file) {
    int host_length;
    const char *host = host_of(outcome->url, &host_length);
    char *message = read_message(file);
    char until[32];
    say_until(until, outcome);
    size_t size = (size_t)host_length + (message ? strlen(message) : 0) + 100;
    char *sentence = allocate(size);
    snprintf(sentence, size, "%.*s %s %d%s%s%s", host_length, host, *until ? "refuses with" : "answered",
             outcome->status, until, message ? ": " : "", message ? message : "");
    free(message);

    return sentence;
}

char *fetch(const char *url, const char *file) {
    // A server that stops sending would otherwise keep the download open for ever.
    // curl refuses to run with one of its options for failing if the user has another one in ~/.curlrc.
    const char *const arguments[] = {"curl",          "--silent",    "--location", "--globoff", "--connect-timeout", "30",
                                     "--speed-time",  "60",          "--speed-limit", "1000",   "--write-out",       OUTCOME,
                                     "--output",      file,          "--url",      url,         NULL};
    char *output;
    size_t length;
    // An empty answer leaves the file as it was.
    platform_delete(file);
    int result = platform_filter(arguments, "", 0, &output, &length);

    if (!output) {
        return duplicate("curl didn’t run to its end.");
    }

    char *text = memcpy(allocate(length + 1), output, length);
    text[length] = 0;
    free(output);
    Outcome outcome = read_outcome(text);
    char *sentence = outcome.status >= 400   ? describe_refusal(&outcome, file)
                     : result == 0           ? NULL
                     : *outcome.problem != 0 ? on_one_line(outcome.problem, strlen(outcome.problem))
                                             : duplicate("The download failed.");
    free(text);

    return sentence;
}
