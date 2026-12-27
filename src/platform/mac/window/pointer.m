#import "pointer.h"
#import "text_input.h"

#include "app.h"

@implementation EditorView (Pointer)

- (NSPoint)pointOf:(NSEvent *)event {
    return [self convertPoint:event.locationInWindow fromView:nil];
}

- (void)mouseDown:(NSEvent *)event {
    // Clicking elsewhere accepts what is being composed, as in other Mac apps.
    [self unmarkText];
    [self.inputContext discardMarkedText];
    NSPoint point = [self pointOf:event];

    if (event.modifierFlags & NSEventModifierFlagControl) {
        app_right_click((float)point.x, (float)point.y);
        return;
    }

    if (event.modifierFlags & NSEventModifierFlagCommand) {
        app_follow((float)point.x, (float)point.y);
        return;
    }

    app_mouse_down((float)point.x, (float)point.y, (int)event.clickCount,
                   event.modifierFlags & NSEventModifierFlagShift);
}

- (void)rightMouseDown:(NSEvent *)event {
    [self unmarkText];
    [self.inputContext discardMarkedText];
    NSPoint point = [self pointOf:event];
    app_right_click((float)point.x, (float)point.y);
}

- (void)mouseDragged:(NSEvent *)event {
    NSPoint point = [self pointOf:event];
    app_mouse_drag((float)point.x, (float)point.y);
}

- (void)mouseUp:(NSEvent *)event {
    app_mouse_up();
}

- (void)mouseMoved:(NSEvent *)event {
    NSPoint point = [self pointOf:event];
    app_hold_command(event.modifierFlags & NSEventModifierFlagCommand);
    app_mouse_move((float)point.x, (float)point.y);
    [self showPointerAt:point];
}

- (void)flagsChanged:(NSEvent *)event {
    app_hold_command(event.modifierFlags & NSEventModifierFlagCommand);
    [super flagsChanged:event];
}

- (void)showPointer {
    [self showPointerAt:[self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil]];
}

- (void)showPointerAt:(NSPoint)point {
    bool text = app_over_text((float)point.x, (float)point.y) && NSPointInRect(point, self.bounds);
    bool edge = app_over_edge((float)point.x, (float)point.y) && NSPointInRect(point, self.bounds);
    NSCursor *plain = edge ? NSCursor.resizeLeftRightCursor : text ? NSCursor.IBeamCursor : NSCursor.arrowCursor;
    [app_over_link() ? NSCursor.pointingHandCursor : plain set];
}

- (void)mouseExited:(NSEvent *)event {
    app_mouse_leave();
}

- (void)scrollWheel:(NSEvent *)event {
    CGFloat x = event.scrollingDeltaX;
    CGFloat y = event.scrollingDeltaY;

    // A mouse wheel counts in lines and a trackpad in points.
    if (!event.hasPreciseScrollingDeltas) {
        x *= 20;
        y *= 20;
    }

    // Fingers never move perfectly straight, so follow only the main direction.
    if (fabs(x) > fabs(y)) {
        y = 0;
    } else {
        x = 0;
    }

    app_scroll((float)-x, (float)-y);
}

@end
