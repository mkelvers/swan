#pragma once

#import <AppKit/AppKit.h>
#import "renderer.h"
@interface EditorView : NSView
- (instancetype)initWithRenderer:(Renderer *)renderer;
- (void)syncWithWindow;
@end
