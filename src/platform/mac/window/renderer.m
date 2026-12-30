#import "renderer.h"

#import "characters.h"

#include "editor/text/allocate.h"

#include <math.h>
#include <simd/simd.h>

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

static simd_float4 premultiplied(uint32_t color) {
    float alpha = (float)(color & 0xFF) / 255;

    return simd_make_float4((float)(color >> 24) / 255 * alpha, (float)(color >> 16 & 0xFF) / 255 * alpha,
                            (float)(color >> 8 & 0xFF) / 255 * alpha, alpha);
}

@implementation Renderer {
    id<MTLRenderPipelineState> _pipeline;
    Characters *_characters;
    float _scale;
    Quad *_quads;
    size_t _capacity;
}

- (instancetype)init {
    self = [super init];
    _device = MTLCreateSystemDefaultDevice();
    _queue = [_device newCommandQueue];
    _characters = [[Characters alloc] initWithDevice:_device];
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
}

- (FontSize)loadFont:(float)points scale:(float)scale {
    _scale = scale;
    [_characters loadFont:points scale:scale];

    return (FontSize){(float)_characters.cellWidth / scale, (float)_characters.cellHeight / scale};
}

// Stops at the first character without room, unless there can't be more room.
- (BOOL)buildQuads:(const Frame *)frame {
    BOOL complete = YES;
    uint32_t height = _characters.cellHeight;
    float cell = (float)_characters.cellWidth;
    float margin = (float)_characters.margin;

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

        uint32_t cells = (uint32_t)MAX(1, lroundf(item->width * _scale / cell));
        const char *text = frame->text + item->text;
        size_t length = item->text_length;
        Slot slot;
        BOOL found = item->icon ? [_characters findIcon:text length:length cells:cells slot:&slot]
                                : [_characters find:text length:length cells:cells bold:item->bold slot:&slot];

        if (!found && !_characters.full) {
            return NO;
        }

        if (!found) {
            quad->box = simd_make_float4(0, 0, 0, 0);
            complete = NO;
            continue;
        }

        quad->kind = slot.kind;
        quad->box = simd_make_float4(roundf(x) - margin, roundf(y), slot.width, height);
        quad->source = simd_make_float4(slot.x, slot.y, slot.width, height);
    }

    return complete;
}

// Whether most of the characters in the textures are on screen, so that starting over would hardly make room.
- (BOOL)showsMost:(const Frame *)frame {
    NSMutableSet<NSNumber *> *shown = [NSMutableSet new];

    for (size_t i = 0; i < frame->count; i++) {
        const Quad *quad = &_quads[i];

        if (quad->kind != KIND_SOLID) {
            [shown addObject:@((uint64_t)quad->kind << 32 | (uint64_t)quad->source.x << 16 | (uint64_t)quad->source.y)];
        }
    }

    return shown.count > _characters.count / 2;
}

- (void)fitQuads:(const Frame *)frame {
    if ([self buildQuads:frame] || (_characters.full && [self showsMost:frame])) {
        return;
    }

    // When the textures fill up, start over with only what is on screen now. They grow if that doesn't fit either.
    [_characters forgetAll];

    while (![self buildQuads:frame] && !_characters.full) {
        [_characters grow];
    }
}

- (void)draw:(const Frame *)frame into:(id<MTLTexture>)target with:(id<MTLCommandBuffer>)commands {
    if (frame->count > _capacity) {
        _capacity = frame->count * 2;
        _quads = reallocate(_quads, _capacity * sizeof *_quads);
    }

    [self fitQuads:frame];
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
        [encoder setFragmentTexture:_characters.masks atIndex:0];
        [encoder setFragmentTexture:_characters.colors ?: _characters.masks atIndex:1];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:frame->count];
    }

    [encoder endEncoding];
}

@end
