#import "start_view.h"

#import <QuartzCore/CADisplayLink.h>

#import "view.h"

#include "app.h"
#include "view/theme.h"

#define SCALE (1.0 / 3)
#define MARGIN 16
#define TITLE_BAR_HEIGHT 28
#define LIFT_SECONDS 0.06

typedef struct {
    // The id of its path in icon.svg.
    const char *name;
    int shade;
    // Where and how far it turns and grows when the wings lift.
    NSPoint hinge;
    CGFloat degrees;
    CGFloat growth;
} Fold;

static const Fold folds[] = {
    {"tail-fold", 1, {650, 640}, 6, 0},
    {"body-fold", 2, {0, 0}, 0, 0},
    {"beak-fold", 0, {0, 0}, 0, 0},
    {"neck-fold", 1, {0, 0}, 0, 0},
    {"wing-fold", 0, {337, 680}, -7, 0.06},
};
#define FOLD_COUNT (sizeof folds / sizeof *folds)
// Everything that the swan covers in the icon, also with its wings lifted.
static const NSRect area = {{180, 245}, {640, 440}};
static const NSPoint middle = {501.65, 500.65};

static const Fold *fold_named(NSString *name) {
    for (size_t i = 0; i < FOLD_COUNT; i++) {
        if ([name isEqualToString:@(folds[i].name)]) {
            return &folds[i];
        }
    }

    return NULL;
}

// Knows only straight lines between absolute points, and gives nil for anything else.
static NSBezierPath *shape_from(NSString *commands) {
    NSBezierPath *shape = [NSBezierPath bezierPath];
    NSScanner *scanner = [NSScanner scannerWithString:commands];
    scanner.caseSensitive = YES;

    while (!scanner.atEnd) {
        if (!shape.empty && [scanner scanString:@"Z" intoString:NULL]) {
            [shape closePath];
            continue;
        }

        BOOL moves = [scanner scanString:@"M" intoString:NULL];
        NSPoint point;

        if ((!moves && (shape.empty || ![scanner scanString:@"L" intoString:NULL])) ||
            ![scanner scanDouble:&point.x] || ![scanner scanDouble:&point.y]) {
            return nil;
        }

        moves ? [shape moveToPoint:point] : [shape lineToPoint:point];
    }

    return shape.empty ? nil : shape;
}

@implementation StartView {
    // Both in the order that icon.svg draws them.
    NSArray<NSBezierPath *> *_shapes;
    const Fold *_folds[FOLD_COUNT];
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
    [self readShapes];

    return self;
}

// Draws no swan at all if a part of it is missing or unknown.
- (void)readShapes {
    char *path = platform_resource("icon.svg");
    NSError *error = nil;
    NSXMLDocument *drawing = [[NSXMLDocument alloc] initWithContentsOfURL:[NSURL fileURLWithPath:@(path)]
                                                                  options:0
                                                                    error:&error];
    NSMutableArray<NSBezierPath *> *shapes = [NSMutableArray array];
    NSString *problem = drawing ? nil : error.localizedDescription;

    // The tile behind the swan has no id.
    for (NSXMLElement *element in [drawing.rootElement elementsForName:@"path"]) {
        NSString *name = [element attributeForName:@"id"].stringValue;

        if (!name) {
            continue;
        }

        const Fold *fold = fold_named(name);
        NSBezierPath *shape = shape_from([element attributeForName:@"d"].stringValue ?: @"");

        if (!fold || !shape || shapes.count == FOLD_COUNT) {
            problem = [NSString stringWithFormat:@"Swan can't draw the path \"%@\".", name];
            break;
        }

        _folds[shapes.count] = fold;
        [shapes addObject:shape];
    }

    if (!problem && shapes.count < FOLD_COUNT) {
        problem = @"A part of the swan is missing.";
    }

    if (problem) {
        fprintf(stderr, "swan: %s: %s\n", path, problem.UTF8String);
    } else {
        _shapes = shapes;
    }

    free(path);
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
    const uint32_t *shades = theme_for(view_is_dark(self))->logo;
    CGFloat pressed = self.highlighted ? 0.97 : 1;
    NSAffineTransform *place = [NSAffineTransform transform];
    [place scaleBy:self.bounds.size.width / area.size.width];
    [place translateXBy:middle.x - area.origin.x yBy:middle.y - area.origin.y];
    [place scaleBy:pressed];
    [place translateXBy:-middle.x yBy:-middle.y];

    for (size_t i = 0; i < _shapes.count; i++) {
        const Fold *fold = _folds[i];
        NSBezierPath *path = [_shapes[i] copy];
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
