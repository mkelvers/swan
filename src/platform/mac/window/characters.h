#pragma once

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
// There is no room for more characters, and there can't be more room either.
@property(readonly) BOOL full;
- (instancetype)initWithDevice:(id<MTLDevice>)device;
- (void)loadFont:(float)points scale:(float)scale;
- (void)forgetAll;
// How many it keeps, without the plain ones.
- (size_t)count;
// Makes more room after a texture had none left, and keeps all characters where they are.
- (void)grow;
- (id<MTLTexture>)masks;
- (id<MTLTexture>)colors;
// Returns NO if the texture is full.
- (BOOL)find:(const char *)text length:(size_t)length cells:(uint32_t)cells bold:(BOOL)bold slot:(Slot *)slot;
- (BOOL)findIcon:(const char *)text length:(size_t)length cells:(uint32_t)cells slot:(Slot *)slot;
@end
