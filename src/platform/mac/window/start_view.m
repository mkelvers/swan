#import "start_view.h"

#import <QuartzCore/CADisplayLink.h>

#import "view.h"

#include "app.h"

#define SCALE (1.0 / 3)
#define MARGIN 16
#define TITLE_BAR_HEIGHT 28
#define LIFT_SECONDS 0.06

typedef struct {
    int shade;
    int count;
    NSPoint points[5];
    // Where and how far it turns and grows when the wings lift.
    NSPoint hinge;
    CGFloat degrees;
    CGFloat growth;
} Fold;

// The same swan as in icon.svg.
static const Fold folds[] = {
    {1, 4, {{629.7, 596.7}, {633.6, 602.5}, {794.5, 394.5}, {673.8, 680}}, {650, 640}, 6, 0},
    {2, 3, {{337, 680}, {629.7, 596.7}, {673.8, 680}}, {0, 0}, 0, 0},
    {0, 4, {{208.8, 515.5}, {280, 456.3}, {292, 500}, {289.5, 498.7}}, {0, 0}, 0, 0},
    {1, 5, {{280, 456.3}, {326.8, 468.3}, {385, 558.3}, {337, 680}, {289.5, 498.7}}, {0, 0}, 0, 0},
    {0, 4, {{337, 680}, {385, 558.3}, {681.6, 321.3}, {629.7, 596.7}}, {337, 680}, -7, 0.06},
};
static const uint32_t light_shades[] = {0xC9C9D1FF, 0xA9A9B4FF, 0x8C8C99FF};
static const uint32_t dark_shades[] = {0xF1F1F4FF, 0xC2C2C9FF, 0x8F8F99FF};
// Everything that the swan covers in the icon, also with its wings lifted.
static const NSRect area = {{180, 245}, {640, 440}};
static const NSPoint middle = {501.65, 500.65};

@implementation StartView {
    CGFloat _lift;
    BOOL _hovered;
    CADisplayLink *_animation;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    self.title = @"";
    self.bordered = NO;
    self.toolTip = @"Open";
    self.accessibilityLabel = @"Open";
    self.target = self;
    self.action = @selector(open:);
    // The editor keeps the keyboard, and Return opens there.
    self.refusesFirstResponder = YES;
    // Without a mask, AppKit doesn't tell the view that the window has a new size.
    self.autoresizingMask = NSViewMinXMargin | NSViewMaxXMargin | NSViewMinYMargin | NSViewMaxYMargin;
    NSTrackingAreaOptions options =
        NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect;
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:options owner:self userInfo:nil]];

    return self;
}

- (void)open:(id)sender {
    app_command(COMMAND_OPEN);
    // The mouse may have left while the panel was open.
    NSPoint mouse = [self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil];
    [self hover:self.window && NSPointInRect(mouse, self.bounds)];
}

- (BOOL)isFlipped {
    return YES;
}

- (void)hover:(BOOL)hovered {
    _hovered = hovered;

    if (NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion) {
        _lift = hovered;
        self.needsDisplay = YES;
    } else if (!_animation && _lift != hovered) {
        _animation = [self displayLinkWithTarget:self selector:@selector(animate:)];
        [_animation addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
}

- (void)stopAnimation {
    [_animation invalidate];
    _animation = nil;
}

- (void)animate:(CADisplayLink *)link {
    CGFloat left = (_hovered - _lift) * exp(-link.duration / LIFT_SECONDS);
    _lift = _hovered - left;

    if (fabs(left) < 0.002) {
        _lift = _hovered;
        [self stopAnimation];
    }

    self.needsDisplay = YES;
}

- (void)mouseEntered:(NSEvent *)event {
    [self hover:YES];
}

- (void)mouseExited:(NSEvent *)event {
    [self hover:NO];
}

- (void)highlight:(BOOL)highlighted {
    [super highlight:highlighted];
    self.needsDisplay = YES;
}

// Keeps the swan in the middle, and shrinks it only when the window is too small.
- (void)place {
    if (!self.superview) {
        return;
    }

    NSSize outside = self.superview.bounds.size;
    CGFloat height = outside.height - TITLE_BAR_HEIGHT;
    CGFloat above = middle.y - area.origin.y;
    CGFloat scale = MIN(SCALE, MIN((outside.width - 2 * MARGIN) / area.size.width, height / 2 / above));
    scale = MAX(scale, 0.01);
    self.frame = NSMakeRect(round(outside.width / 2 - (middle.x - area.origin.x) * scale),
                            round(height / 2 - above * scale), round(area.size.width * scale),
                            round(area.size.height * scale));
    self.needsDisplay = YES;
}

- (void)viewDidMoveToSuperview {
    [super viewDidMoveToSuperview];
    [self stopAnimation];
    _hovered = NO;
    _lift = 0;
    [self place];
}

- (void)resizeWithOldSuperviewSize:(NSSize)size {
    [self place];
}

- (void)drawRect:(NSRect)dirty {
    const uint32_t *shades = view_is_dark(self) ? dark_shades : light_shades;
    CGFloat pressed = self.highlighted ? 0.97 : 1;
    NSAffineTransform *place = [NSAffineTransform transform];
    [place scaleBy:self.bounds.size.width / area.size.width];
    [place translateXBy:middle.x - area.origin.x yBy:middle.y - area.origin.y];
    [place scaleBy:pressed];
    [place translateXBy:-middle.x yBy:-middle.y];

    for (size_t i = 0; i < sizeof folds / sizeof *folds; i++) {
        const Fold *fold = &folds[i];
        NSBezierPath *path = [NSBezierPath bezierPath];

        for (int j = 0; j < fold->count; j++) {
            j == 0 ? [path moveToPoint:fold->points[j]] : [path lineToPoint:fold->points[j]];
        }

        [path closePath];
        NSAffineTransform *turn = [place copy];
        [turn translateXBy:fold->hinge.x yBy:fold->hinge.y];
        [turn rotateByDegrees:fold->degrees * _lift];
        [turn scaleBy:1 + fold->growth * _lift];
        [turn translateXBy:-fold->hinge.x yBy:-fold->hinge.y];
        [path transformUsingAffineTransform:turn];
        [color_from(shades[fold->shade]) setFill];
        [path fill];
    }
}

@end
