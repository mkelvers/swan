#import "characters.h"

#import "view/frame.h"

#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>

#include <math.h>

typedef struct {
    id<MTLTexture> __strong texture;
    uint32_t size;
    uint32_t x;
    uint32_t y;
} Atlas;

enum { MASK_SIZE = 2048, COLOR_SIZE = 1024 };

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
static const unsigned char icon_font[] = {
#embed "../../../view/seti.ttf"
};
#pragma clang diagnostic pop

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

// Points right for a closed folder and down for an open one.
static void draw_arrow(CGContextRef context, double x, double y, double size, bool open) {
    double along = size * 0.17;
    double across = size * 0.34;
    CGContextSetLineWidth(context, size * 0.115);
    CGContextSetLineCap(context, kCGLineCapRound);
    CGContextSetLineJoin(context, kCGLineJoinRound);

    if (open) {
        CGContextMoveToPoint(context, x - across, y + along);
        CGContextAddLineToPoint(context, x, y - along);
        CGContextAddLineToPoint(context, x + across, y + along);
    } else {
        CGContextMoveToPoint(context, x - along, y + across);
        CGContextAddLineToPoint(context, x + along, y);
        CGContextAddLineToPoint(context, x - along, y - across);
    }

    CGContextStrokePath(context);
}

@implementation Characters {
    id<MTLDevice> _device;
    CTFontRef _fonts[STYLE_COUNT];
    CTFontDescriptorRef _icons;
    float _baseline;
    Atlas _masks;
    Atlas _colors;
    Slot _plain[STYLE_COUNT][128];
    NSMutableDictionary<NSData *, NSValue *> *_others[STYLE_COUNT];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device {
    self = [super init];
    _device = device;
    NSData *data = [NSData dataWithBytesNoCopy:(void *)icon_font length:sizeof icon_font freeWhenDone:NO];
    _icons = CTFontManagerCreateFontDescriptorFromData((__bridge CFDataRef)data);
    assert(_icons);

    return self;
}

- (void)dealloc {
    [self releaseFonts];
    CFRelease(_icons);
}

- (void)releaseFonts {
    for (int i = 0; i < STYLE_COUNT && _fonts[i]; i++) {
        CFRelease(_fonts[i]);
    }
}

- (void)loadFont:(float)points scale:(float)scale {
    [self releaseFonts];

    // Working in pixels keeps every cell on whole ones, which keeps text sharp.
    NSFont *font = [NSFont monospacedSystemFontOfSize:(CGFloat)(points * scale) weight:NSFontWeightRegular];
    _fonts[STYLE_PLAIN] = (CTFontRef)CFBridgingRetain(font);
    font = [NSFont monospacedSystemFontOfSize:(CGFloat)(points * scale) weight:NSFontWeightBold];
    _fonts[STYLE_BOLD] = (CTFontRef)CFBridgingRetain(font);
    // The icons leave much of their box empty.
    _fonts[STYLE_ICON] = CTFontCreateWithFontDescriptor(_icons, (CGFloat)(points * scale * 18 / 13), NULL);

    UniChar character = '0';
    CGGlyph glyph;
    CGSize advance;
    CTFontGetGlyphsForCharacters(_fonts[STYLE_PLAIN], &character, &glyph, 1);
    CTFontGetAdvancesForGlyphs(_fonts[STYLE_PLAIN], kCTFontOrientationHorizontal, &glyph, &advance, 1);
    double ascent = CTFontGetAscent(_fonts[STYLE_PLAIN]);
    double descent = CTFontGetDescent(_fonts[STYLE_PLAIN]);
    _cellWidth = (uint32_t)lround(advance.width);
    _cellHeight = (uint32_t)lroundf(roundf(points * 1.5f) * scale);
    _margin = (_cellWidth + 1) / 2;
    _baseline = (float)round((_cellHeight - ascent - descent) / 2 + descent);
    [self forgetAll];
}

- (void)forgetAll {
    // Frames still being drawn may use the old textures, so replace them rather
    // than write over them. The one for emoji is made when first needed.
    memset(_plain, 0, sizeof _plain);

    for (int i = 0; i < STYLE_COUNT; i++) {
        _others[i] = [NSMutableDictionary new];
    }

    _masks = (Atlas){[self textureWithSize:MASK_SIZE format:MTLPixelFormatR8Unorm], MASK_SIZE, 0, 0};
    _colors = (Atlas){nil, COLOR_SIZE, 0, 0};
}

- (id<MTLTexture>)masks {
    return _masks.texture;
}

- (id<MTLTexture>)colors {
    return _colors.texture;
}

- (id<MTLTexture>)textureWithSize:(NSUInteger)size format:(MTLPixelFormat)format {
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                         width:size
                                                                                        height:size
                                                                                     mipmapped:NO];
    descriptor.usage = MTLTextureUsageShaderRead;

    return [_device newTextureWithDescriptor:descriptor];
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

- (BOOL)rasterise:(const char *)bytes
           length:(size_t)length
            cells:(uint32_t)cells
            style:(CharacterStyle)style
             into:(Slot *)slot {
    CTFontRef font = _fonts[style];
    NSString *text = [[NSString alloc] initWithBytes:bytes length:length encoding:NSUTF8StringEncoding] ?: @"\uFFFD";
    CTLineRef line = [self newLine:text font:font];
    double room = cells * _cellWidth;
    double advance = CTLineGetTypographicBounds(line, NULL, NULL, NULL);

    // Characters from other fonts can be wider than their cells, so shrink those.
    if (style != STYLE_ICON && advance > room + 0.5) {
        CTFontRef smaller = CTFontCreateCopyWithAttributes(font, CTFontGetSize(font) * room / advance, NULL, NULL);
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
        CGContextSetGrayStrokeColor(context, 1, 1);
        double x = _margin + (length == 1 ? 0 : round((room - advance) / 2));
        double y = (double)_baseline;
        bool open = [text isEqualToString:@ICON_OPEN];

        if (style == STYLE_ICON) {
            y = round((_cellHeight - CTFontGetAscent(font) + CTFontGetDescent(font)) / 2);
        }

        if (style == STYLE_ICON && (open || [text isEqualToString:@ICON_CLOSED])) {
            double size = CTFontGetSize(_fonts[STYLE_PLAIN]);
            draw_arrow(context, _margin + room / 2, _cellHeight / 2.0, size, open);
        } else {
            CGContextSetTextPosition(context, x, y);
            CTLineDraw(line, context);
        }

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

- (BOOL)find:(const char *)text
      length:(size_t)length
       cells:(uint32_t)cells
       style:(CharacterStyle)style
        slot:(Slot *)slot {
    if (length == 1 && (unsigned char)text[0] < 128) {
        Slot *plain = &_plain[style][(unsigned char)text[0]];

        if (!plain->ready && ![self rasterise:text length:1 cells:1 style:style into:plain]) {
            return NO;
        }

        *slot = *plain;
        return YES;
    }

    NSData *key = [NSData dataWithBytesNoCopy:(void *)text length:length freeWhenDone:NO];
    NSMutableDictionary<NSData *, NSValue *> *others = _others[style];
    NSValue *known = others[key];

    if (known) {
        [known getValue:slot size:sizeof *slot];
        return YES;
    }

    *slot = (Slot){0};

    if (![self rasterise:text length:length cells:cells style:style into:slot]) {
        return NO;
    }

    others[[NSData dataWithBytes:text length:length]] = [NSValue value:slot withObjCType:@encode(Slot)];

    return YES;
}

@end
