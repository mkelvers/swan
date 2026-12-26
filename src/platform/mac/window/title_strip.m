#import "title_strip.h"

#import <QuartzCore/QuartzCore.h>

#import "view.h"

#include "view/theme.h"

@implementation TitleStrip {
    CALayer *_sidebar;
    CALayer *_edge;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    self.wantsLayer = YES;
    _sidebar = [CALayer layer];
    _edge = [CALayer layer];
    [self.layer addSublayer:_sidebar];
    [self.layer addSublayer:_edge];

    return self;
}

- (void)showSidebar:(float)width dark:(bool)dark {
    const Theme *theme = theme_for(dark);
    CGFloat height = self.bounds.size.height;
    // Layers would otherwise glide to their new size, while the sidebar below is there at once.
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _sidebar.frame = CGRectMake(0, 0, width, height);
    _sidebar.backgroundColor = color_from(theme->raised).CGColor;
    _edge.frame = CGRectMake(width - 1, 0, width > 0 ? 1 : 0, height);
    _edge.backgroundColor = color_from(theme->border).CGColor;
    [CATransaction commit];
}

@end
