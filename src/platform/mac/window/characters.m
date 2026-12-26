#import "characters.h"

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
static const unsigned char file_icons[] = {
#embed "../../../view/icons/file-icons.woff2"
};
static const unsigned char font_awesome[] = {
#embed "../../../view/icons/fontawesome.woff2"
};
static const unsigned char devicons[] = {
#embed "../../../view/icons/devopicons.woff2"
};
static const unsigned char mfizz[] = {
#embed "../../../view/icons/mfixx.woff2"
};
static const unsigned char octicons[] = {
#embed "../../../view/icons/octicons.woff2"
};
#pragma clang diagnostic pop
static const struct {
    const unsigned char *bytes;
    size_t length;
} icon_files[ICON_FONT_COUNT] = {
    [ICON_FILE_ICONS] = {file_icons, sizeof file_icons},
    [ICON_FONT_AWESOME] = {font_awesome, sizeof font_awesome},
    [ICON_DEVICONS] = {devicons, sizeof devicons},
    [ICON_MFIZZ] = {mfizz, sizeof mfizz},
    [ICON_OCTICONS] = {octicons, sizeof octicons},
};

static CGPathRef new_arrow(bool open) {
    CGMutablePathRef line = CGPathCreateMutable();

    if (open) {
        CGPathMoveToPoint(line, NULL, 0, 4.5);
        CGPathAddLineToPoint(line, NULL, 4.5, 0);
        CGPathAddLineToPoint(line, NULL, 9, 4.5);
    } else {
        CGPathMoveToPoint(line, NULL, 0, 9);
        CGPathAddLineToPoint(line, NULL, 4.5, 4.5);
        CGPathAddLineToPoint(line, NULL, 0, 0);
    }

    CGPathRef arrow = CGPathCreateCopyByStrokingPath(line, NULL, 1.5, kCGLineCapRound, kCGLineJoinRound, 10);
    CGPathRelease(line);

    return arrow;
}

static CGPathRef new_icon(CTFontRef font, NSString *text) {
    UniChar units[2] = {0};
    CGGlyph glyphs[2] = {0};
    NSUInteger count = MIN(text.length, 2u);
    [text getCharacters:units range:NSMakeRange(0, count)];

    return CTFontGetGlyphsForCharacters(font, units, glyphs, (CFIndex)count)
               ? CTFontCreatePathForGlyph(font, glyphs[0], NULL)
               : NULL;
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

@implementation Characters {
    id<MTLDevice> _device;
    CTFontRef _font;
    CTFontRef _boldFont;
    float _baseline;
    Atlas _masks;
    Atlas _colors;
    Slot _plain[2][128]; // The second ones are bold.
    NSMutableDictionary<NSData *, NSValue *> *_others[2];
    CTFontRef _iconFonts[ICON_FONT_COUNT];
    NSMutableDictionary<NSData *, NSValue *> *_icons[ICON_FONT_COUNT];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device {
    self = [super init];
    _device = device;

    return self;
}

- (void)dealloc {
    [self releaseFonts];

    for (int i = 0; i < ICON_FONT_COUNT; i++) {
        if (_iconFonts[i]) {
            CFRelease(_iconFonts[i]);
        }
    }
}

- (void)releaseFonts {
    if (_font) {
        CFRelease(_font);
        CFRelease(_boldFont);
    }
}

- (void)loadFont:(float)points scale:(float)scale {
    [self releaseFonts];

    // Working in pixels keeps every cell on whole ones, which keeps text sharp.
    NSFont *font = [NSFont monospacedSystemFontOfSize:(CGFloat)(points * scale) weight:NSFontWeightRegular];
    _font = (CTFontRef)CFBridgingRetain(font);
    font = [NSFont monospacedSystemFontOfSize:(CGFloat)(points * scale) weight:NSFontWeightBold];
    _boldFont = (CTFontRef)CFBridgingRetain(font);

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
    [self forgetAll];
}

- (void)forgetAll {
    // Frames still being drawn may use the old textures, so replace them rather
    // than write over them. The one for emoji is made when first needed.
    memset(_plain, 0, sizeof _plain);
    _others[0] = [NSMutableDictionary new];
    _others[1] = [NSMutableDictionary new];

    for (int i = 0; i < ICON_FONT_COUNT; i++) {
        _icons[i] = [NSMutableDictionary new];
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

- (BOOL)rasterise:(const char *)bytes length:(size_t)length cells:(uint32_t)cells bold:(BOOL)bold into:(Slot *)slot {
    CTFontRef font = bold ? _boldFont : _font;
    NSString *text = [[NSString alloc] initWithBytes:bytes length:length encoding:NSUTF8StringEncoding] ?: @"\uFFFD";
    CTLineRef line = [self newLine:text font:font];
    double room = cells * _cellWidth;
    double advance = CTLineGetTypographicBounds(line, NULL, NULL, NULL);

    // Characters from other fonts can be wider than their cells, so shrink those.
    if (advance > room + 0.5) {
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

- (BOOL)find:(const char *)text length:(size_t)length cells:(uint32_t)cells bold:(BOOL)bold slot:(Slot *)slot {
    if (length == 1 && (unsigned char)text[0] < 128) {
        Slot *plain = &_plain[bold ? 1 : 0][(unsigned char)text[0]];

        if (!plain->ready && ![self rasterise:text length:1 cells:1 bold:bold into:plain]) {
            return NO;
        }

        *slot = *plain;
        return YES;
    }

    NSData *key = [NSData dataWithBytesNoCopy:(void *)text length:length freeWhenDone:NO];
    NSMutableDictionary<NSData *, NSValue *> *others = _others[bold ? 1 : 0];
    NSValue *known = others[key];

    if (known) {
        [known getValue:slot size:sizeof *slot];
        return YES;
    }

    *slot = (Slot){0};

    if (![self rasterise:text length:length cells:cells bold:bold into:slot]) {
        return NO;
    }

    others[[NSData dataWithBytes:text length:length]] = [NSValue value:slot withObjCType:@encode(Slot)];

    return YES;
}

// Its shapes are drawn at any size, so one size will do.
- (CTFontRef)iconFont:(IconFont)font {
    if (!_iconFonts[font]) {
        NSData *data = [NSData dataWithBytesNoCopy:(void *)icon_files[font].bytes
                                            length:icon_files[font].length
                                      freeWhenDone:NO];
        CTFontDescriptorRef descriptor = CTFontManagerCreateFontDescriptorFromData((__bridge CFDataRef)data);
        assert(descriptor);
        _iconFonts[font] = CTFontCreateWithFontDescriptor(descriptor, 100, NULL);
        CFRelease(descriptor);
    }

    return _iconFonts[font];
}

- (void)fill:(CGPathRef)path into:(CGContextRef)context width:(double)width height:(double)height scale:(double)scale {
    CGRect box = CGPathGetPathBoundingBox(path);

    if (scale == 0) {
        scale = MIN(width / box.size.width, height / box.size.height);
    }

    CGContextTranslateCTM(context, (double)CGBitmapContextGetWidth(context) / 2,
                          (double)CGBitmapContextGetHeight(context) / 2);
    CGContextScaleCTM(context, scale, scale);
    CGContextTranslateCTM(context, -CGRectGetMidX(box), -CGRectGetMidY(box));
    CGContextSetGrayFillColor(context, 1, 1);
    CGContextAddPath(context, path);
    CGContextFillPath(context);
}

- (BOOL)findIcon:(const char *)text length:(size_t)length font:(IconFont)font cells:(uint32_t)cells slot:(Slot *)slot {
    NSData *key = [NSData dataWithBytes:text length:length];
    NSValue *known = _icons[font][key];

    if (known) {
        [known getValue:slot size:sizeof *slot];
        return YES;
    }

    *slot = (Slot){.kind = KIND_MASK, .ready = true};
    uint32_t width = cells * _cellWidth + 2 * _margin;

    if (!reserve(&_masks, width, _cellHeight, slot)) {
        return NO;
    }

    NSString *character = [[NSString alloc] initWithData:key encoding:NSUTF8StringEncoding];
    CGPathRef path = font == ICON_ARROW ? new_arrow([character isEqualToString:@ARROW_OPEN])
                                        : new_icon([self iconFont:font], character);
    NSMutableData *pixels = [NSMutableData dataWithLength:(NSUInteger)width * _cellHeight];
    CGContextRef context =
        CGBitmapContextCreate(pixels.mutableBytes, width, _cellHeight, 8, width, NULL, (CGBitmapInfo)kCGImageAlphaOnly);

    if (path && context && !CGPathIsEmpty(path)) {
        // An arrow keeps its size when it turns.
        double scale = font == ICON_ARROW ? _cellHeight / 20.0 : 0;
        [self fill:path into:context width:cells * _cellWidth * 0.95 height:_cellHeight * 0.65 scale:scale];
    }

    [_masks.texture replaceRegion:MTLRegionMake2D(slot->x, slot->y, width, _cellHeight)
                      mipmapLevel:0
                        withBytes:pixels.bytes
                      bytesPerRow:width];
    CGContextRelease(context);
    CGPathRelease(path);
    _icons[font][key] = [NSValue value:slot withObjCType:@encode(Slot)];

    return YES;
}

@end
