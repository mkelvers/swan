#pragma once

#import <Metal/Metal.h>

#include "platform.h"
#include "view/frame.h"

// Draws frames with Metal. Every character is rasterised once by Core Text, kept
// in a texture, and then drawn by copying from it.
@interface Renderer : NSObject

@property(readonly) id<MTLDevice> device;
@property(readonly) id<MTLCommandQueue> queue;

// Drops every cached character, since each is drawn for one size.
- (FontSize)loadFont:(float)points scale:(float)scale;

- (void)draw:(const Frame *)frame into:(id<MTLTexture>)target with:(id<MTLCommandBuffer>)commands;

@end
