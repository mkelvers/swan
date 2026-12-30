#pragma once

#import <Metal/Metal.h>

// shapes.metal has these numbers too.
enum {
    KIND_SOLID,
    KIND_MASK,
    KIND_COLOR,
};
typedef struct {
    uint16_t x;
    uint16_t y;
    uint16_t width;
    uint8_t kind;
    bool ready;
} Slot;
@interface Characters : NSObject
@property(readonly) uint32_t cellWidth;
@property(readonly) uint32_t cellHeight;
@property(readonly) uint32_t margin;
// There is no room for more characters, and `grow` can't make more either.
@property(readonly) BOOL full;
- (instancetype)initWithDevice:(id<MTLDevice>)device;
- (void)loadFont:(float)points scale:(float)scale;
- (void)forgetAll;
// Leaves out the plain ones.
- (size_t)count;
// For when a texture had no room left. All characters stay where they are.
- (void)grow;
- (id<MTLTexture>)masks;
- (id<MTLTexture>)colors;
// Returns NO if the texture is full.
- (BOOL)find:(const char *)text length:(size_t)length cells:(uint32_t)cells bold:(BOOL)bold slot:(Slot *)slot;
- (BOOL)findIcon:(const char *)text length:(size_t)length cells:(uint32_t)cells slot:(Slot *)slot;
@end
