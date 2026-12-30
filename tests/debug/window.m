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
