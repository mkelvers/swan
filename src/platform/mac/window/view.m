#import "view.h"

#import "window.h"

#import <QuartzCore/CAMetalLayer.h>

#import "pointer.h"

#include "app.h"
#include "view/theme.h"

bool view_is_dark(NSView *view) {
    NSAppearanceName name =
        [view.effectiveAppearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];

    return [name isEqualToString:NSAppearanceNameDarkAqua];
}

NSColor *color_from(uint32_t color) {
    return [NSColor colorWithSRGBRed:(CGFloat)(color >> 24) / 255
                               green:(CGFloat)(color >> 16 & 0xFF) / 255
                                blue:(CGFloat)(color >> 8 & 0xFF) / 255
                               alpha:(CGFloat)(color & 0xFF) / 255];
}

@implementation EditorView {
    Renderer *_renderer;
    CAMetalLayer *_metalLayer;
    BOOL _connected;
    bool _overLink;
}

- (instancetype)initWithRenderer:(Renderer *)renderer {
    self = [super initWithFrame:NSMakeRect(0, 0, 900, 640)];
    _renderer = renderer;
    self.wantsLayer = YES;
    self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
    [self registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
    NSTrackingAreaOptions options = NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited |
                                    NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect;
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:options owner:self userInfo:nil]];

    return self;
}

- (CALayer *)makeBackingLayer {
    _metalLayer = [CAMetalLayer layer];
    _metalLayer.device = _renderer.device;
    _metalLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    // Shows each frame together with the window's own changes, so that text stays
    // still while the window is being resized.
    _metalLayer.presentsWithTransaction = YES;
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    _metalLayer.colorspace = space;
    CGColorSpaceRelease(space);

    return _metalLayer;
}

- (BOOL)isFlipped {
    return YES;
}

- (BOOL)isOpaque {
    return YES;
}

- (BOOL)acceptsFirstResponder {
    return YES;
}

- (void)displayLayer:(CALayer *)layer {
    // A link can come and go under a mouse that doesn't move.
    if (_overLink != app_over_link()) {
        _overLink = !_overLink;
        [self showPointer];
    }

    CGFloat scale = _metalLayer.contentsScale;
    CGSize size = CGSizeMake(round(self.bounds.size.width * scale), round(self.bounds.size.height * scale));

    if (!_connected || size.width < 1 || size.height < 1) {
        return;
    }

    if (!CGSizeEqualToSize(_metalLayer.drawableSize, size)) {
        _metalLayer.drawableSize = size;
    }

    id<CAMetalDrawable> drawable = [_metalLayer nextDrawable];

    if (!drawable) {
        return;
    }

    id<MTLCommandBuffer> commands = [_renderer.queue commandBuffer];
    [_renderer draw:app_draw() into:drawable.texture with:commands];
    [commands commit];
    [commands waitUntilScheduled];
    [drawable present];
}

- (void)colorTitleBar {
    const Theme *theme = theme_for(view_is_dark(self));
    // The title bar is see-through. Above the start view it doesn't stand out.
    self.window.backgroundColor = color_from(app_has_start() ? theme->background : theme->title_bar);
}

- (void)syncWithWindow {
    _connected = YES;
    CGFloat scale = self.window ? self.window.backingScaleFactor : 2;
    _metalLayer.contentsScale = scale;
    bool dark = view_is_dark(self);
    [self colorTitleBar];
    app_set_dark(dark);
    app_resize((float)self.bounds.size.width, (float)self.bounds.size.height, (float)scale);
}

- (void)setFrameSize:(NSSize)size {
    [super setFrameSize:size];

    if (_connected) {
        [self syncWithWindow];
    }
}

- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];

    if (_connected) {
        [self syncWithWindow];
    }
}

- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];

    if (_connected) {
        [self syncWithWindow];
    }
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return NSDragOperationCopy;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSDictionary *only_files = @{NSPasteboardURLReadingFileURLsOnlyKey : @YES};
    NSArray<NSURL *> *urls = [sender.draggingPasteboard readObjectsForClasses:@[ NSURL.class ] options:only_files];

    if (urls.count == 0) {
        return NO;
    }

    size_t count;
    const char **paths = paths_of(urls, &count);
    app_open_all(paths, count);
    free(paths);

    return YES;
}

@end
