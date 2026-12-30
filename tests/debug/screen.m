#include "screen.h"

#import "platform/mac/window/window.h"

#include "app.h"
#include "colouring.h"
#include "documents/tabs.h"
#include "seam.h"
#include "sides.h"
#include "view/theme.h"

#include <math.h>
#include <string.h>

enum { SCALE = 2 };

static const Frame *frame;
static id<MTLTexture> picture;
static id<MTLCommandBuffer> drawing;

void show_window_for_debugging(float width, float height) {
    EditorView *view = window_view();
    [view.window setContentSize:NSMakeSize((CGFloat)width, (CGFloat)height)];
    app_resize(width, height, SCALE);
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:(NSUInteger)width * SCALE
                                                                                        height:(NSUInteger)height * SCALE
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageRenderTarget;
    descriptor.storageMode = MTLStorageModeShared;
    Renderer *renderer = [view valueForKey:@"renderer"];
    picture = [renderer.device newTextureWithDescriptor:descriptor];
}

void draw_now(void) {
    pending.dirty = false;
    Event event = event_begin("window.drawn");
    Turn turn = turn_begin(cause);
    @autoreleasepool {
        Renderer *renderer = [window_view() valueForKey:@"renderer"];
        frame = app_draw();
        drawing = [renderer.queue commandBuffer];
        [renderer draw:frame into:picture with:drawing];
        [drawing commit];
    }
    turn_end(turn, "draw");
    json_number(&event.fields, "items", (double)frame->count);
    event_end(&event);
}

static NSData *pixels(void) {
    draw_now();
    [drawing waitUntilCompleted];
    NSMutableData *data = [NSMutableData dataWithLength:picture.width * 4 * picture.height];
    [picture getBytes:data.mutableBytes
          bytesPerRow:picture.width * 4
           fromRegion:MTLRegionMake2D(0, 0, picture.width, picture.height)
          mipmapLevel:0];

    return data;
}

bool write_picture(const char *path) {
    NSData *data = pixels();
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate((void *)data.bytes, picture.width, picture.height, 8,
                                                 picture.width * 4, space,
                                                 (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGImageRef image = CGBitmapContextCreateImage(context);
    NSData *png = [[[NSBitmapImageRep alloc] initWithCGImage:image] representationUsingType:NSBitmapImageFileTypePNG
                                                                                  properties:@{}];
    CGImageRelease(image);
    CGContextRelease(context);
    CGColorSpaceRelease(space);

    return [png writeToFile:@(path) atomically:YES];
}
