#import "start_view.h"

#import "view.h"

#include "app.h"
#include "view/theme.h"

#define BIRD_WIDTH 168
#define BIRD_HEIGHT 104
#define GAP 32
#define BUTTON_HEIGHT 44
#define PADDING 18
#define MARGIN 16
#define TITLE_BAR_HEIGHT 28

@interface OpenButton : NSButton
@property(nonatomic) CGFloat scale;
@end

@implementation OpenButton

- (NSAttributedString *)label:(NSString *)text color:(NSColor *)color {
    NSFont *font = [NSFont systemFontOfSize:16 * self.scale weight:NSFontWeightMedium];

    return [[NSAttributedString alloc] initWithString:text
                                           attributes:@{NSFontAttributeName : font, NSForegroundColorAttributeName : color}];
}

- (NSSize)intrinsicContentSize {
    NSColor *any = NSColor.blackColor;
    CGFloat text = [self label:self.title color:any].size.width + [self label:@"⌘O" color:any].size.width;

    return NSMakeSize(ceil(text + 3 * PADDING * self.scale), round(BUTTON_HEIGHT * self.scale));
}

- (void)drawRect:(NSRect)dirty {
    const Theme *theme = theme_for(view_is_dark(self));
    NSColor *color = color_from(theme->background);
    CGFloat radius = 10 * self.scale;
    CGFloat padding = PADDING * self.scale;
    [[color_from(theme->text) colorWithAlphaComponent:self.highlighted ? 0.8 : 1] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:radius yRadius:radius] fill];
    NSAttributedString *title = [self label:self.title color:color];
    NSAttributedString *shortcut = [self label:@"⌘O" color:[color colorWithAlphaComponent:0.65]];
    CGFloat y = round((self.bounds.size.height - title.size.height) / 2);
    [title drawAtPoint:NSMakePoint(padding, y)];
    [shortcut drawAtPoint:NSMakePoint(self.bounds.size.width - padding - shortcut.size.width, y)];
}

@end

typedef struct {
    int shade;
    int count;
    NSPoint points[5];
} Fold;

// The same swan as in icon.svg.
static const Fold folds[] = {
    {1, 4, {{629.7, 596.7}, {633.6, 602.5}, {794.5, 394.5}, {673.8, 680}}},
    {2, 3, {{337, 680}, {629.7, 596.7}, {673.8, 680}}},
    {0, 4, {{208.8, 515.5}, {280, 456.3}, {292, 500}, {289.5, 498.7}}},
    {1, 5, {{280, 456.3}, {326.8, 468.3}, {385, 558.3}, {337, 680}, {289.5, 498.7}}},
    {0, 4, {{337, 680}, {385, 558.3}, {681.6, 321.3}, {629.7, 596.7}}},
};
static const uint32_t light_shades[] = {0xC9C9D1FF, 0xA9A9B4FF, 0x8C8C99FF};
static const uint32_t dark_shades[] = {0xF1F1F4FF, 0xC2C2C9FF, 0x8F8F99FF};

@implementation StartView {
    OpenButton *_button;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    _button = [OpenButton buttonWithTitle:@"Open" target:self action:@selector(open:)];
    // The editor keeps the keyboard, and Return opens there.
    _button.refusesFirstResponder = YES;
    [self addSubview:_button];
    // Without a mask, AppKit doesn't tell the view that the window has a new size.
    self.autoresizingMask = NSViewMinXMargin | NSViewMaxXMargin | NSViewMinYMargin | NSViewMaxYMargin;

    return self;
}

- (void)open:(id)sender {
    app_command(COMMAND_OPEN);
}

- (BOOL)isFlipped {
    return YES;
}

// Keeps its full size in the middle, and shrinks only when the window is too small for it.
- (void)place {
    if (!self.superview) {
        return;
    }

    NSSize outside = self.superview.bounds.size;
    CGFloat height = BIRD_HEIGHT + GAP + BUTTON_HEIGHT;
    CGFloat available = outside.height - TITLE_BAR_HEIGHT;
    CGFloat scale = MIN(1, MIN((available - MARGIN) / height, (outside.width - 2 * MARGIN) / BIRD_WIDTH));
    scale = MAX(scale, 0.1);
    _button.scale = scale;
    NSSize button = _button.intrinsicContentSize;
    NSSize size = NSMakeSize(ceil(BIRD_WIDTH * scale), ceil((BIRD_HEIGHT + GAP) * scale) + button.height);
    self.frame = NSMakeRect(round((outside.width - size.width) / 2), round((available - size.height) / 2), size.width,
                            size.height);
    _button.frame = NSMakeRect(round((size.width - button.width) / 2), size.height - button.height, button.width,
                               button.height);
    self.needsDisplay = YES;
    _button.needsDisplay = YES;
}

- (void)viewDidMoveToSuperview {
    [super viewDidMoveToSuperview];
    [self place];
}

- (void)resizeWithOldSuperviewSize:(NSSize)size {
    [self place];
}

- (void)drawRect:(NSRect)dirty {
    const uint32_t *shades = view_is_dark(self) ? dark_shades : light_shades;
    CGFloat scale = self.bounds.size.width / 600;

    for (size_t i = 0; i < sizeof folds / sizeof *folds; i++) {
        NSBezierPath *path = [NSBezierPath bezierPath];

        for (int j = 0; j < folds[i].count; j++) {
            NSPoint point = folds[i].points[j];
            point = NSMakePoint((point.x - 200) * scale, (point.y - 315) * scale);
            j == 0 ? [path moveToPoint:point] : [path lineToPoint:point];
        }

        [path closePath];
        [color_from(shades[folds[i].shade]) setFill];
        [path fill];
    }
}

@end
