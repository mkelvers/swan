#pragma once

#import <AppKit/AppKit.h>

#import "renderer.h"

// The window's content. It passes input to the app and shows what the app draws.
@interface EditorView : NSView <NSTextInputClient>

- (instancetype)initWithRenderer:(Renderer *)renderer;

// Tells the app the size and appearance of the view as they are now. Call it once
// after app_start(); from then on the view keeps the app up to date itself.
- (void)syncWithWindow;

@end
