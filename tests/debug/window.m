#include "app.h"
#include "seam.h"

#import <AppKit/AppKit.h>

FontSize seen_platform_font(float points, float scale) {
    Event event = event_begin("window.font");
    FontSize size = platform_font(points, scale);
    json_number(&event.fields, "points", points);
    json_number(&event.fields, "scale", scale);
    json_number(&event.fields, "cell_width", size.cell_width);
    json_number(&event.fields, "line_height", size.line_height);
    event_end(&event);

    return size;
}

// The real one would draw for a display as well. screen.m draws instead, once for as many of these as there are.
void seen_platform_redraw(void) {
    seen_site = (Site){0};
    pending.dirty = true;
}

void seen_platform_title(const char *path, bool modified) {
    Event event = event_begin("window.title");
    json_text(&event.fields, "path", path);
    json_flag(&event.fields, "modified", modified);
    platform_title(path, modified);
    event_now(&event);
}

void seen_platform_appearance(Appearance appearance) {
    static const char *const names[] = {"system", "light", "dark"};
    Event event = event_begin("window.appearance");
    json_text(&event.fields, "appearance", names[appearance]);
    platform_appearance(appearance);
    event_now(&event);
}

void seen_platform_show_start(void) {
    Event event = event_begin("window.start_shown");
    platform_show_start();
    event_now(&event);
}

void seen_platform_hide_start(void) {
    Event event = event_begin("window.start_hidden");
    platform_hide_start();
    event_now(&event);
}

void seen_platform_quit(void) {
    Event event = event_begin("app.quit");
    event_now(&event);
    pending.quit = app_may_close(); // The system asks this again before an app ends.
}

_Noreturn void seen_platform_broken(const char *path, const char *problem) {
    Event event = event_begin("app.broken");
    json_text(&event.fields, "path", path);
    event_failed(&event, problem);
    event_now(&event);
    platform_broken(path, problem);
}

// The real clipboard code, with a clipboard that main.m made for this run.
char *seen_platform_paste(size_t *length) {
    Event event = event_begin("clipboard.paste");
    char *text = platform_paste(length);
    json_number(&event.fields, "bytes", text ? (double)*length : 0);

    if (text && records_text) {
        json_bytes(&event.fields, "text", text, *length);
    }

    event_end(&event);

    return text;
}

void seen_platform_copy(const char *text, size_t length) {
    Event event = event_begin("clipboard.copy");
    platform_copy(text, length);
    NSData *stored = [[NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString]
        dataUsingEncoding:NSUTF8StringEncoding];
    json_number(&event.fields, "bytes", (double)length);
    json_number(&event.fields, "stored_bytes", (double)stored.length);

    if (records_text) {
        json_bytes(&event.fields, "text", text, length);
    }

    event_end(&event);
}

void seen_platform_copy_files(const char *const *paths, size_t count, bool cut) {
    Event event = event_begin("clipboard.copy_files");
    platform_copy_files(paths, count, cut);
    json_open(&event.fields, "paths", '[');

    for (size_t i = 0; i < count; i++) {
        json_text(&event.fields, NULL, paths[i]);
    }

    json_close(&event.fields, ']');
    json_flag(&event.fields, "cut", cut);
    event_end(&event);
}

bool seen_platform_has_files(void) {
    Event event = event_begin("clipboard.has_files");
    bool has = platform_has_files();
    json_flag(&event.fields, "files", has);
    event_end(&event);

    return has;
}

char **seen_platform_paste_files(size_t *count, bool *cut) {
    Event event = event_begin("clipboard.paste_files");
    char **paths = platform_paste_files(count, cut);
    json_open(&event.fields, "paths", '[');

    for (size_t i = 0; i < *count; i++) {
        json_text(&event.fields, NULL, paths[i]);
    }

    json_close(&event.fields, ']');
    json_flag(&event.fields, "cut", *cut);
    event_end(&event);

    return paths;
}
