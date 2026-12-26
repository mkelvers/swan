#pragma once

#import <AppKit/AppKit.h>
#import "renderer.h"
bool view_is_dark(NSView *view);
NSColor *color_from(uint32_t color);
@interface EditorView : NSView
- (instancetype)initWithRenderer:(Renderer *)renderer;
- (void)syncWithWindow;
- (void)colorTitleBar;
@end
