#pragma once

#import <AppKit/AppKit.h>
#import "renderer.h"
bool is_dark(void);
NSColor *color_from(uint32_t color);
@interface EditorView : NSView
- (instancetype)initWithRenderer:(Renderer *)renderer;
- (void)syncWithWindow;
- (void)syncAppearance;
- (void)colorTitleBar;
@end
