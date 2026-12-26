#pragma once

#import <Metal/Metal.h>
#include "platform/platform.h"
#include "view/frame.h"
@interface Renderer : NSObject
@property(readonly) id<MTLDevice> device;
@property(readonly) id<MTLCommandQueue> queue;
- (FontSize)loadFont:(float)points scale:(float)scale;
- (void)draw:(const Frame *)frame into:(id<MTLTexture>)target with:(id<MTLCommandBuffer>)commands;
@end
