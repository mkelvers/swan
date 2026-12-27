#include "releases.h"

#include "editor/text/allocate.h"
#include "platform/platform.h"

#include <string.h>
#include <yyjson.h>

#define NODE_SITE "https://nodejs.org/dist/"

void free_release(Release *release) {
    free(release->version);
    free(release->url);
    free(release->checksum);
    *release = (Release){0};
}

static char *together(const char *first, const char *second, const char *third) {
    size_t size = strlen(first) + strlen(second) + strlen(third) + 1;
    char *text = allocate(size);
    snprintf(text, size, "%s%s%s", first, second, third);

    return text;
}

char *replace_mark(const char *pattern, const char *mark, const char *text) {
    char *result = duplicate(pattern);
    size_t done = 0;

    for (char *found; (found = strstr(result + done, mark));) {
        done = (size_t)(found - result) + strlen(text);
        *found = 0;
        char *longer = together(result, text, found + strlen(mark));
        free(result);
        result = longer;
    }

    return result;
}

char *with_version(const char *pattern, const char *version) {
    return version ? replace_mark(pattern, "{version}", version) : duplicate(pattern);
}

// It becomes part of a path.
static bool is_version(const char *text) {
    size_t length = strlen(text);

    return length > 0 && length <= 64 && *text != '.' &&
           strspn(text, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-_+") == length;
}

static char *copy_version(const char *text) {
    text += text && *text == 'v';

    return text && is_version(text) ? duplicate(text) : NULL;
}

static char *copy_url(const char *text) {
    return text && strncmp(text, "https://", 8) == 0 ? duplicate(text) : NULL;
}

static char *copy_checksum(const char *text) {
    return text && is_checksum(text) ? duplicate(text) : NULL;
}

static const char *text_at(yyjson_val *object, const char *key) {
    return yyjson_get_str(yyjson_obj_get(object, key));
}

// npm writes the bytes of a checksum as base64.
static char *read_integrity(const char *text) {
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    enum { BYTES = 64 };

    if (!text || strncmp(text, "sha512-", 7) != 0) {
        return NULL;
    }

    char *checksum = allocate(2 * BYTES + 1);
    unsigned bits = 0;
    int held = 0;
    size_t count = 0;

    for (text += 7; *text && *text != '=' && count < BYTES; text++) {
        const char *digit = strchr(digits, *text);

        if (!digit) {
            break;
        }

        bits = bits << 6 | (unsigned)(digit - digits);
        held += 6;

        if (held >= 8) {
            held -= 8;
            snprintf(checksum + 2 * count++, 3, "%02x", bits >> held & 0xFF);
        }
    }

    if (count == BYTES) {
        return checksum;
    }

    free(checksum);

    return NULL;
}

static Release read_github(const ServerSource *source, yyjson_val *root) {
    Release release = {.version = copy_version(text_at(root, "tag_name"))};
    char *wanted = with_version(source->file, release.version);
    yyjson_arr_iter files = yyjson_arr_iter_with(yyjson_obj_get(root, "assets"));

    for (yyjson_val *file; !release.url && (file = yyjson_arr_iter_next(&files));) {
        if (yyjson_equals_str(yyjson_obj_get(file, "name"), wanted)) {
            const char *digest = text_at(file, "digest");
            release.url = copy_url(text_at(file, "browser_download_url"));
            release.checksum = digest && strncmp(digest, "sha256:", 7) == 0 ? copy_checksum(digest + 7) : NULL;
        }
    }

    free(wanted);

    return release;
}

static char *node_file(const char *version) {
    const char *system = strcmp(platform_name(), "mac-arm64") == 0 ? "darwin-arm64"
                         : strcmp(platform_name(), "mac-x64") == 0 ? "darwin-x64"
                                                                   : NULL;
    char *before = system ? together("node-v", version, "-") : NULL;
    char *file = before ? together(before, system, ".tar.gz") : NULL;
    free(before);

    return file;
}

// The newest one with long-term support. They come newest first.
static Release read_node(yyjson_val *root) {
    Release release = {0};
    yyjson_arr_iter versions = yyjson_arr_iter_with(root);

    for (yyjson_val *item; !release.version && (item = yyjson_arr_iter_next(&versions));) {
        if (yyjson_is_str(yyjson_obj_get(item, "lts"))) {
            release.version = copy_version(text_at(item, "version"));
        }
    }

    char *file = release.version ? node_file(release.version) : NULL;
    char *folder = file ? together(NODE_SITE "v", release.version, "/") : NULL;
    release.url = folder ? together(folder, file, "") : NULL;
    free(file);
    free(folder);

    return release;
}

Release read_release(const ServerSource *source, const char *text, size_t length) {
    yyjson_doc *document = yyjson_read(text, length, 0);
    yyjson_val *root = yyjson_doc_get_root(document);
    Release release = {0};

    switch (source->kind) {
    case DOWNLOAD_FIXED:
        break;
    case DOWNLOAD_GITHUB:
        release = read_github(source, root);
        break;
    case DOWNLOAD_NPM: {
        yyjson_val *package = yyjson_obj_get(root, "dist");
        release.version = copy_version(text_at(root, "version"));
        release.url = copy_url(text_at(package, "tarball"));
        release.checksum = read_integrity(text_at(package, "integrity"));
        break;
    }
    case DOWNLOAD_EXTENSION: {
        yyjson_val *files = yyjson_obj_get(root, "files");
        release.version = copy_version(text_at(root, "version"));
        release.url = copy_url(text_at(files, "download"));
        release.checksum = copy_url(text_at(files, "sha256"));
        break;
    }
    case DOWNLOAD_GO:
        release.version = copy_version(text_at(root, "Version"));
        release.url = release.version ? duplicate(source->place) : NULL;
        break;
    case DOWNLOAD_NODE:
        release = read_node(root);
        break;
    }

    yyjson_doc_free(document);

    return release;
}

char *checksum_in(const char *list, const char *file) {
    for (const char *line = list; *line;) {
        size_t length = strcspn(line, "\r\n");
        size_t size = strcspn(line, " \t\r\n");
        const char *name = line + size + strspn(line + size, " \t*");
        size_t name_length = (size_t)(line + length - name);

        // A list for one file may leave out its name.
        if (name_length == 0 || (name_length == strlen(file) && strncmp(name, file, name_length) == 0)) {
            char *text = memcpy(allocate(size + 1), line, size);
            text[size] = 0;
            char *checksum = copy_checksum(text);
            free(text);

            if (checksum) {
                return checksum;
            }
        }

        line += length;
        line += strspn(line, "\r\n");
    }

    return NULL;
}

bool fetch(const char *url, const char *file) {
    // A server that stops sending would otherwise keep the download open for ever.
    const char *const arguments[] = {"curl",          "--fail",        "--silent", "--location",   "--globoff",
                                     "--connect-timeout", "30",        "--speed-time", "60",       "--speed-limit",
                                     "1000",          "--output",      file,       "--url",        url, NULL};

    return platform_run(arguments);
}

// Returns NULL if it can't be read.
static char *fetch_text(const char *url, const char *temporary, size_t *length) {
    char *file = path_join(temporary, "answer");
    char *bytes = NULL;
    FileStamp stamp;
    char error[ERROR_LIMIT];

    if (!fetch(url, file) || !platform_read(file, &bytes, length, &stamp, error)) {
        free(file);
        return NULL;
    }

    char *text = memcpy(allocate(*length + 1), bytes, *length);
    text[*length] = 0;
    free(bytes);
    free(file);

    return text;
}

static char *site_of(const ServerSource *source) {
    switch (source->kind) {
    case DOWNLOAD_FIXED:
        return NULL;
    case DOWNLOAD_GITHUB:
        return together("https://api.github.com/repos/", source->place, "/releases/latest");
    case DOWNLOAD_NPM:
        return together("https://registry.npmjs.org/", source->place, "/latest");
    case DOWNLOAD_EXTENSION:
        return together("https://open-vsx.org/api/", source->place, "");
    case DOWNLOAD_GO:
        return together("https://proxy.golang.org/", source->place, "/@latest");
    case DOWNLOAD_NODE:
        return duplicate(NODE_SITE "index.json");
    }

    return NULL;
}

static void fetch_checksum(const ServerSource *source, const char *temporary, Release *release) {
    char *list_url = source->kind == DOWNLOAD_NODE ? together(NODE_SITE "v", release->version, "/SHASUMS256.txt")
                                                   : duplicate(release->checksum);
    size_t length;
    char *list = fetch_text(list_url, temporary, &length);
    free(release->checksum);
    release->checksum = list ? checksum_in(list, strrchr(release->url, '/') + 1) : NULL;
    free(list_url);
    free(list);
}

bool find_release(const ServerSource *source, const char *temporary, Release *release) {
    *release = (Release){0};

    if (source->kind == DOWNLOAD_FIXED) {
        release->version = is_version(source->version) ? duplicate(source->version) : NULL;
        release->url = duplicate(source->place);
        release->checksum = duplicate(source->checksum);
    } else {
        char *site = site_of(source);
        size_t length;
        char *text = fetch_text(site, temporary, &length);
        *release = text ? read_release(source, text, length) : (Release){0};
        free(site);
        free(text);
        bool separate = source->kind == DOWNLOAD_NODE || (source->kind == DOWNLOAD_EXTENSION && release->checksum);

        if (separate && release->version && release->url) {
            fetch_checksum(source, temporary, release);
        }
    }

    if (release->version && release->url && (release->checksum || source->kind == DOWNLOAD_GO)) {
        return true;
    }

    free_release(release);

    return false;
}
