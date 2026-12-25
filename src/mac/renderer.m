#import "renderer.h"

#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>

#include "text/allocate.h"

#include <math.h>
#include <simd/simd.h>

enum {
    KIND_SOLID,
    KIND_MASK,  // Text, tinted with the item's colour.
    KIND_COLOR, // Emoji, which bring their own colours.
};

// Matches `Quad` in the shader below. Positions are in pixels.
typedef struct {
    simd_float4 box;
    simd_float4 source;
    simd_float4 color;
    uint32_t kind;
    uint32_t padding[3];
} Quad;

static NSString *const shader = @"\n\
#include <metal_stdlib>\n\
using namespace metal;\n\
struct Quad { float4 box; float4 source; float4 color; uint kind; uint padding[3]; };\n\
struct Corner { float4 position [[position]]; float2 source; float4 color [[flat]]; uint kind [[flat]]; };\n\
vertex Corner corner(uint vertex_index [[vertex_id]], uint quad_index [[instance_id]],\n\
                     constant Quad *quads [[buffer(0)]], constant float2 &size [[buffer(1)]]) {\n\
    Quad quad = quads[quad_index];\n\
    float2 unit = float2(vertex_index & 1, vertex_index >> 1);\n\
    float2 point = quad.box.xy + unit * quad.box.zw;\n\
    Corner out;\n\
    out.position = float4(point.x / size.x * 2 - 1, 1 - point.y / size.y * 2, 0, 1);\n\
    out.source = quad.source.xy + unit * quad.source.zw;\n\
    out.color = quad.color;\n\
    out.kind = quad.kind;\n\
    return out;\n\
}\n\
fragment float4 shade(Corner in [[stage_in]], texture2d<float> masks [[texture(0)]],\n\
                      texture2d<float> colors [[texture(1)]]) {\n\
    uint2 pixel = uint2(in.source);\n\
    if (in.kind == 1) { return in.color * masks.read(pixel).r; }\n\
    if (in.kind == 2) { return colors.read(pixel); }\n\
    return in.color;\n\
}\n";

// Characters are packed left to right in rows of equal height.
typedef struct {
    id<MTLTexture> __strong texture;
    uint32_t size;
    uint32_t x;
    uint32_t y;
} Atlas;

typedef struct {
    uint16_t x;
    uint16_t y;
    uint16_t width;
    uint8_t kind;
    bool ready;
} Slot;

enum { MASK_SIZE = 2048, COLOR_SIZE = 1024 };

@implementation Renderer {
    id<MTLRenderPipelineState> _pipeline;
    CTFontRef _font;
    float _scale;
    uint32_t _cellWidth;
    uint32_t _cellHeight;
    uint32_t _margin; // Room for strokes that reach outside their cell.
    float _baseline;
    Atlas _masks;
    Atlas _colors;
    Slot _plain[128];
    NSMutableDictionary<NSData *, NSValue *> *_others;
    Quad *_quads;
    size_t _capacity;
}

- (instancetype)init {
    self = [super init];
    _device = MTLCreateSystemDefaultDevice();
    _queue = [_device newCommandQueue];
    NSError *error = nil;
    id<MTLLibrary> library = [_device newLibraryWithSource:shader options:nil error:&error];
    MTLRenderPipelineDescriptor *descriptor = [MTLRenderPipelineDescriptor new];
    descriptor.vertexFunction = [library newFunctionWithName:@"corner"];
    descriptor.fragmentFunction = [library newFunctionWithName:@"shade"];
    MTLRenderPipelineColorAttachmentDescriptor *attachment = descriptor.colorAttachments[0];
    attachment.pixelFormat = MTLPixelFormatBGRA8Unorm;
    attachment.blendingEnabled = YES;
    attachment.sourceRGBBlendFactor = MTLBlendFactorOne;
    attachment.sourceAlphaBlendFactor = MTLBlendFactorOne;
    attachment.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    attachment.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    _pipeline = library ? [_device newRenderPipelineStateWithDescriptor:descriptor error:&error] : nil;

    if (!_pipeline) {
        NSLog(@"swan: can't draw with this graphics card: %@", error);
        abort();
    }

    return self;
}

- (void)dealloc {
    free(_quads);

    if (_font) {
        CFRelease(_font);
    }
}

- (FontSize)loadFont:(float)points scale:(float)scale {
    if (_font) {
        CFRelease(_font);
    }

    // Working in pixels keeps every cell on whole ones, which keeps text sharp.
    NSFont *font = [NSFont monospacedSystemFontOfSize:(CGFloat)(points * scale) weight:NSFontWeightRegular];
    _font = (CTFontRef)CFBridgingRetain(font);
    _scale = scale;

    UniChar character = '0';
    CGGlyph glyph;
    CGSize advance;
    CTFontGetGlyphsForCharacters(_font, &character, &glyph, 1);
    CTFontGetAdvancesForGlyphs(_font, kCTFontOrientationHorizontal, &glyph, &advance, 1);
    double ascent = CTFontGetAscent(_font);
    double descent = CTFontGetDescent(_font);
    _cellWidth = (uint32_t)lround(advance.width);
    _cellHeight = (uint32_t)lroundf(roundf(points * 1.5f) * scale);
    _margin = (_cellWidth + 1) / 2;
    _baseline = (float)round((_cellHeight - ascent - descent) / 2 + descent);
    [self forgetCharacters];

    return (FontSize){(float)_cellWidth / scale, (float)_cellHeight / scale};
}

- (void)forgetCharacters {
    // Frames still being drawn may use the old textures, so replace them rather
    // than write over them. The one for emoji is made when first needed.
    memset(_plain, 0, sizeof _plain);
    _others = [NSMutableDictionary new];
    _masks = (Atlas){[self textureWithSize:MASK_SIZE format:MTLPixelFormatR8Unorm], MASK_SIZE, 0, 0};
    _colors = (Atlas){nil, COLOR_SIZE, 0, 0};
}

- (id<MTLTexture>)textureWithSize:(NSUInteger)size format:(MTLPixelFormat)format {
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                         width:size
                                                                                        height:size
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageShaderRead;

    return [_device newTextureWithDescriptor:descriptor];
}

static bool reserve(Atlas *atlas, uint32_t width, uint32_t height, Slot *slot) {
    if (atlas->x + width > atlas->size) {
        atlas->x = 0;
        atlas->y += height;
    }

    if (atlas->y + height > atlas->size || width > atlas->size) {
        return false;
    }

    slot->x = (uint16_t)atlas->x;
    slot->y = (uint16_t)atlas->y;
    slot->width = (uint16_t)width;
    atlas->x += width;

    return true;
}

static bool has_color(CTLineRef line) {
    for (id run in (__bridge NSArray *)CTLineGetGlyphRuns(line)) {
        CFDictionaryRef attributes = CTRunGetAttributes((__bridge CTRunRef)run);
        CTFontRef font = CFDictionaryGetValue(attributes, kCTFontAttributeName);

        if (font && (CTFontGetSymbolicTraits(font) & kCTFontTraitColorGlyphs)) {
            return true;
        }
    }

    return false;
}

- (CTLineRef)newLine:(NSString *)text font:(CTFontRef)font {
    NSDictionary *attributes = @{
        (id)kCTFontAttributeName : (__bridge id)font,
        (id)kCTForegroundColorFromContextAttributeName : @YES,
        (id)kCTLigatureAttributeName : @0,
    };
    NSAttributedString *string = [[NSAttributedString alloc] initWithString:text attributes:attributes];

    return CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)string);
}

// Rasterises a character that spans `cells` cells. Returns false when full.
- (BOOL)rasterise:(const char *)bytes length:(size_t)length cells:(uint32_t)cells into:(Slot *)slot {
    NSString *text = [[NSString alloc] initWithBytes:bytes length:length encoding:NSUTF8StringEncoding] ?: @"\uFFFD";
    CTLineRef line = [self newLine:text font:_font];
    double room = cells * _cellWidth;
    double advance = CTLineGetTypographicBounds(line, NULL, NULL, NULL);

    // Characters from other fonts can be wider than their cells, so shrink those.
    if (advance > room + 0.5) {
        CTFontRef smaller = CTFontCreateCopyWithAttributes(_font, CTFontGetSize(_font) * room / advance, NULL, NULL);
        CFRelease(line);
        line = [self newLine:text font:smaller];
        CFRelease(smaller);
        advance = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    }

    bool color = has_color(line);
    uint32_t width = cells * _cellWidth + 2 * _margin;
    Atlas *atlas = color ? &_colors : &_masks;

    if (color && !atlas->texture) {
        atlas->texture = [self textureWithSize:COLOR_SIZE format:MTLPixelFormatBGRA8Unorm];
    }

    if (!reserve(atlas, width, _cellHeight, slot)) {
        CFRelease(line);
        return NO;
    }

    size_t stride = color ? width * 4 : width;
    void *pixels = calloc(_cellHeight, stride);
    CGColorSpaceRef space = color ? CGColorSpaceCreateWithName(kCGColorSpaceSRGB) : NULL;
    CGBitmapInfo info = color ? (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little
                              : (CGBitmapInfo)kCGImageAlphaOnly;
    CGContextRef context = pixels ? CGBitmapContextCreate(pixels, width, _cellHeight, 8, stride, space, info) : NULL;

    if (context) {
        CGContextSetShouldSmoothFonts(context, false);
        CGContextSetGrayFillColor(context, 1, 1);
        double x = _margin + (length == 1 ? 0 : round((room - advance) / 2));
        CGContextSetTextPosition(context, x, (CGFloat)_baseline);
        CTLineDraw(line, context);
        CGContextRelease(context);
        [atlas->texture replaceRegion:MTLRegionMake2D(slot->x, slot->y, width, _cellHeight)
                          mipmapLevel:0
                            withBytes:pixels
                          bytesPerRow:stride];
    }

    slot->kind = color ? KIND_COLOR : KIND_MASK;
    slot->ready = true;
    CGColorSpaceRelease(space);
    CFRelease(line);
    free(pixels);

    return YES;
}

- (BOOL)find:(const char *)text length:(size_t)length cells:(uint32_t)cells slot:(Slot *)slot {
    if (length == 1 && (unsigned char)text[0] < 128) {
        Slot *plain = &_plain[(unsigned char)text[0]];

        if (!plain->ready && ![self rasterise:text length:1 cells:1 into:plain]) {
            return NO;
        }

        *slot = *plain;
        return YES;
    }

    NSData *key = [NSData dataWithBytesNoCopy:(void *)text length:length freeWhenDone:NO];
    NSValue *known = _others[key];

    if (known) {
        [known getValue:slot size:sizeof *slot];
        return YES;
    }

    *slot = (Slot){0};

    if (![self rasterise:text length:length cells:cells into:slot]) {
        return NO;
    }

    _others[[NSData dataWithBytes:text length:length]] = [NSValue value:slot withObjCType:@encode(Slot)];

    return YES;
}

static simd_float4 premultiplied(uint32_t color) {
    float alpha = (float)(color & 0xFF) / 255;

    return simd_make_float4((float)(color >> 24) / 255 * alpha, (float)(color >> 16 & 0xFF) / 255 * alpha,
                            (float)(color >> 8 & 0xFF) / 255 * alpha, alpha);
}

// Returns false when a character didn't fit in the textures.
- (BOOL)buildQuads:(const Frame *)frame {
    BOOL complete = YES;

    for (size_t i = 0; i < frame->count; i++) {
        const DrawItem *item = &frame->items[i];
        Quad *quad = &_quads[i];
        float x = item->x * _scale;
        float y = item->y * _scale;
        *quad = (Quad){
            .box = simd_make_float4(x, y, item->width * _scale, item->height * _scale),
            .color = premultiplied(item->color),
        };

        if (item->text_length == 0) {
            continue;
        }

        uint32_t cells = (uint32_t)MAX(1, lroundf(item->width * _scale / (float)_cellWidth));
        Slot slot;

        if (![self find:frame->text + item->text length:item->text_length cells:cells slot:&slot]) {
            quad->box = simd_make_float4(0, 0, 0, 0);
            complete = NO;
            continue;
        }

        quad->kind = slot.kind;
        quad->box = simd_make_float4(roundf(x) - (float)_margin, roundf(y), slot.width, _cellHeight);
        quad->source = simd_make_float4(slot.x, slot.y, slot.width, _cellHeight);
    }

    return complete;
}

- (void)draw:(const Frame *)frame into:(id<MTLTexture>)target with:(id<MTLCommandBuffer>)commands {
    if (frame->count > _capacity) {
        _capacity = frame->count * 2;
        _quads = reallocate(_quads, _capacity * sizeof *_quads);
    }

    // When the textures fill up, start over with only what is on screen now.
    if (![self buildQuads:frame]) {
        [self forgetCharacters];
        [self buildQuads:frame];
    }

    simd_float4 background = premultiplied(frame->background);
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = target;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    pass.colorAttachments[0].clearColor =
        MTLClearColorMake((double)background.x, (double)background.y, (double)background.z, 1);
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];

    if (frame->count > 0) {
        id<MTLBuffer> quads = [_device newBufferWithBytes:_quads
                                                   length:frame->count * sizeof *_quads
                                                  options:MTLResourceStorageModeShared];
        simd_float2 size = simd_make_float2(target.width, target.height);
        [encoder setRenderPipelineState:_pipeline];
        [encoder setVertexBuffer:quads offset:0 atIndex:0];
        [encoder setVertexBytes:&size length:sizeof size atIndex:1];
        [encoder setFragmentTexture:_masks.texture atIndex:0];
        [encoder setFragmentTexture:_colors.texture ?: _masks.texture atIndex:1];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:frame->count];
    }

    [encoder endEncoding];
}

@end
