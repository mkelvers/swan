#pragma once

#import <AppKit/AppKit.h>
#import "renderer.h"
@interface EditorView : NSView <NSTextInputClient>
- (instancetype)initWithRenderer:(Renderer *)renderer;
- (void)syncWithWindow;
@end
