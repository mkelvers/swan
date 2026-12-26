#pragma once

#import "view/frame.h"

#import <Metal/Metal.h>

// The shader in renderer.m knows these numbers.
enum {
    KIND_SOLID,
    KIND_MASK,
    KIND_COLOR,
};
// Where a character is in its texture.
typedef struct {
    uint16_t x;
    uint16_t y;
    uint16_t width;
    uint8_t kind;
    bool ready;
} Slot;
// Draws each character once, and keeps it in a texture.
@interface Characters : NSObject
@property(readonly) uint32_t cellWidth;
@property(readonly) uint32_t cellHeight;
@property(readonly) uint32_t margin;
- (instancetype)initWithDevice:(id<MTLDevice>)device;
- (void)loadFont:(float)points scale:(float)scale;
- (void)forgetAll;
- (id<MTLTexture>)masks;
- (id<MTLTexture>)colors;
// Returns NO if the texture is full.
- (BOOL)find:(const char *)text length:(size_t)length cells:(uint32_t)cells bold:(BOOL)bold slot:(Slot *)slot;
- (BOOL)findIcon:(const char *)text length:(size_t)length font:(IconFont)font cells:(uint32_t)cells slot:(Slot *)slot;
@end
