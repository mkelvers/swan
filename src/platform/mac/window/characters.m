#import "characters.h"

#import "platform/platform.h"

#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>

#include <math.h>

// An atlas only grows down, so that everything in it can stay where it is.
typedef struct {
    id<MTLTexture> __strong texture;
    uint32_t width;
    uint32_t height;
    uint32_t x;
    uint32_t y;
    bool full;
} Atlas;

enum {
    MASK_WIDTH = 4096,
    MASK_HEIGHT = 1024,
    COLOR_WIDTH = 4096,
    COLOR_HEIGHT = 256,
    MAX_HEIGHT = 16384, // Every Mac that Swan supports can have this.
};

static NSImage *load_icon(const char *name, size_t length) {
    NSString *file = [[NSString alloc] initWithBytes:name length:length encoding:NSUTF8StringEncoding];
    char *path = platform_resource([@"icons" stringByAppendingPathComponent:file].fileSystemRepresentation);
    NSImage *image = [[NSImage alloc] initWithContentsOfFile:@(path)];
    free(path);

    return image;
}

static double brightness(const unsigned char *pixel) {
    return (0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2]) / pixel[3];
}

// Leaves one byte for each pixel at the start of the same memory. The main shade of an icon gets all of the row's
// color, whether it is dark, bright or see-through, so that every icon is as strong as the names. The other shades get
// less.
static void remove_color(unsigned char *pixels, size_t count) {
    enum { SHADES = 16 };
    double weights[SHADES] = {0};
    double sums[SHADES] = {0};
    int main = 0;
    unsigned char most = 1;

    for (size_t i = 0; i < count; i++) {
        const unsigned char *pixel = pixels + i * 4;

        if (pixel[3] > 0) {
            double shade = brightness(pixel);
            int slot = MIN(SHADES - 1, (int)(shade * SHADES));
            weights[slot] += pixel[3];
            sums[slot] += shade * pixel[3];
            main = weights[slot] > weights[main] ? slot : main;
            most = MAX(most, pixel[3]);
        }
    }

    double shade = weights[main] > 0 ? sums[main] / weights[main] : 0;

    for (size_t i = 0; i < count; i++) {
        const unsigned char *pixel = pixels + i * 4;
        double other = pixel[3] > 0 ? fabs(brightness(pixel) - shade) : 0;
        pixels[i] = (unsigned char)lround(pixel[3] * 255.0 / most * (1 - fmin(0.75, other * 1.5)));
    }
}

static bool reserve(Atlas *atlas, uint32_t width, uint32_t height, Slot *slot) {
    if (atlas->x + width > atlas->width) {
        atlas->x = 0;
        atlas->y += height;
    }

    if (atlas->y + height > atlas->height || width > atlas->width) {
        atlas->full = true;
        return false;
    }

    slot->x = (uint16_t)atlas->x;
    slot->y = (uint16_t)atlas->y;
    slot->width = (uint16_t)width;
    atlas->x += width;

    return true;
}

static bool uses_color_font(CTLineRef line) {
    for (id run in (__bridge NSArray *)CTLineGetGlyphRuns(line)) {
        CFDictionaryRef attributes = CTRunGetAttributes((__bridge CTRunRef)run);
        CTFontRef font = CFDictionaryGetValue(attributes, kCTFontAttributeName);

        if (font && (CTFontGetSymbolicTraits(font) & kCTFontTraitColorGlyphs)) {
            return true;
        }
    }

    return false;
}

// Fonts with colors also have characters without any, such as digits, which have to follow the color of the text.
static bool keep_only_mask(unsigned char *pixels, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const unsigned char *pixel = pixels + i * 4;

        for (size_t channel = 0; channel < 3; channel++) {
            if (abs(pixel[channel] * 2 - pixel[3]) > 2) {
                return false;
            }
        }
    }

    for (size_t i = 0; i < count; i++) {
        pixels[i] = pixels[i * 4 + 3];
    }

    return true;
}

static NSString *without_joiners(NSString *text) {
    NSCharacterSet *joiners = [NSCharacterSet characterSetWithCharactersInString:@"\uFE0F\u200D"];

    return [[text componentsSeparatedByCharactersInSet:joiners] componentsJoinedByString:@""];
}

@implementation Characters {
    id<MTLDevice> _device;
    CTFontRef _font;
    CTFontRef _boldFont;
    float _baseline;
    Atlas _masks;
    Atlas _colors;
    Slot _plain[2][128];
    // The hash of NSData is nearly the same for many Chinese characters, so the keys are strings.
    NSMutableDictionary<NSString *, NSValue *> *_others[2];
    NSMutableDictionary<NSData *, NSValue *> *_icons;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device {
    self = [super init];
    _device = device;

    return self;
}

- (void)dealloc {
    [self releaseFonts];
}

- (void)releaseFonts {
    if (_font) {
        CFRelease(_font);
        CFRelease(_boldFont);
    }
}

- (void)loadFont:(float)points scale:(float)scale {
    [self releaseFonts];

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
    // Frames that are still being drawn may use the old textures, so these can't be written over.
    memset(_plain, 0, sizeof _plain);
    _others[0] = [NSMutableDictionary new];
    _others[1] = [NSMutableDictionary new];
    _icons = [NSMutableDictionary new];
    _masks = (Atlas){.width = MASK_WIDTH, .height = MASK_HEIGHT};
    _masks.texture = [self textureWithWidth:MASK_WIDTH height:MASK_HEIGHT format:MTLPixelFormatR8Unorm];
    _colors = (Atlas){.width = COLOR_WIDTH, .height = COLOR_HEIGHT};
    _full = NO;
}

- (size_t)count {
    return _others[0].count + _others[1].count + _icons.count;
}

- (BOOL)grow:(Atlas *)atlas {
    if (!atlas->full || atlas->height == MAX_HEIGHT) {
        return NO;
    }

    id<MTLTexture> old = atlas->texture;
    id<MTLTexture> texture = [self textureWithWidth:atlas->width height:atlas->height * 2 format:old.pixelFormat];

    if (!texture) {
        return NO;
    }

    if (atlas->y > 0) {
        NSUInteger stride = atlas->width * (old.pixelFormat == MTLPixelFormatR8Unorm ? 1 : 4);
        NSMutableData *pixels = [NSMutableData dataWithLength:stride * atlas->y];
        MTLRegion used = MTLRegionMake2D(0, 0, atlas->width, atlas->y);
        [old getBytes:pixels.mutableBytes bytesPerRow:stride fromRegion:used mipmapLevel:0];
        [texture replaceRegion:used mipmapLevel:0 withBytes:pixels.bytes bytesPerRow:stride];
    }

    atlas->texture = texture;
    atlas->height *= 2;
    atlas->full = false;

    return YES;
}

- (void)grow {
    BOOL masks = [self grow:&_masks];
    BOOL colors = [self grow:&_colors];
    _full = !masks && !colors;
}

- (id<MTLTexture>)masks {
    return _masks.texture;
}

- (id<MTLTexture>)colors {
    return _colors.texture;
}

- (id<MTLTexture>)textureWithWidth:(NSUInteger)width height:(NSUInteger)height format:(MTLPixelFormat)format {
    MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                         width:width
                                                                                        height:height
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
    if (_full) {
        return NO;
    }

    CTFontRef font = bold ? _boldFont : _font;
    NSString *text = [[NSString alloc] initWithBytes:bytes length:length encoding:NSUTF8StringEncoding] ?: @"\uFFFD";
    CTLineRef line = [self newLine:text font:font];
    double room = cells * _cellWidth;
    double advance = CTLineGetTypographicBounds(line, NULL, NULL, NULL);

    if (advance > room + 0.5) {
        CTFontRef smaller = CTFontCreateCopyWithAttributes(font, CTFontGetSize(font) * room / advance, NULL, NULL);
        CFRelease(line);
        line = [self newLine:text font:smaller];
        CFRelease(smaller);
        advance = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    }

    bool color = uses_color_font(line);
    uint32_t width = cells * _cellWidth + 2 * _margin;
    size_t stride = color ? width * 4 : width;
    unsigned char *pixels = calloc(_cellHeight, stride);
    CGColorSpaceRef space = color ? CGColorSpaceCreateWithName(kCGColorSpaceSRGB) : NULL;
    CGBitmapInfo info = color ? (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little
                              : (CGBitmapInfo)kCGImageAlphaOnly;
    CGContextRef context = pixels ? CGBitmapContextCreate(pixels, width, _cellHeight, 8, stride, space, info) : NULL;

    bool drawn = context;

    if (drawn) {
        CGContextSetShouldSmoothFonts(context, false);
        // Next to a color, as in a letter with a skin tone, this shade stays, and both themes have to show it.
        CGFloat shade = color ? 0.5 : 1;
        CGContextSetRGBFillColor(context, shade, shade, shade, 1);
        double x = _margin + (length == 1 ? 0 : round((room - advance) / 2));
        CGContextSetTextPosition(context, x, (CGFloat)_baseline);
        CTLineDraw(line, context);
        CGContextRelease(context);
    }

    CGColorSpaceRelease(space);
    CFRelease(line);

    if (color && drawn && keep_only_mask(pixels, (size_t)width * _cellHeight)) {
        NSString *plain = without_joiners(text);

        // These chose the font with colors for nothing, and its digits are tiny.
        if (plain.length > 0 && plain.length < text.length) {
            free(pixels);
            return [self rasterise:plain.UTF8String length:strlen(plain.UTF8String) cells:cells bold:bold into:slot];
        }

        color = false;
        stride = width;
    }

    Atlas *atlas = color ? &_colors : &_masks;

    if (color && !atlas->texture) {
        atlas->texture = [self textureWithWidth:COLOR_WIDTH height:COLOR_HEIGHT format:MTLPixelFormatBGRA8Unorm];
    }

    if (!reserve(atlas, width, _cellHeight, slot)) {
        free(pixels);
        return NO;
    }

    if (drawn) {
        [atlas->texture replaceRegion:MTLRegionMake2D(slot->x, slot->y, width, _cellHeight)
                          mipmapLevel:0
                            withBytes:pixels
                          bytesPerRow:stride];
    }

    slot->kind = color ? KIND_COLOR : KIND_MASK;
    slot->ready = true;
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

    NSString *key = [[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding] ?: @"\uFFFD";
    NSMutableDictionary<NSString *, NSValue *> *others = _others[bold ? 1 : 0];
    NSValue *known = others[key];

    if (known) {
        [known getValue:slot size:sizeof *slot];
        return YES;
    }

    *slot = (Slot){0};

    if (![self rasterise:text length:length cells:cells bold:bold into:slot]) {
        return NO;
    }

    others[key] = [NSValue value:slot withObjCType:@encode(Slot)];

    return YES;
}

- (BOOL)findIcon:(const char *)text length:(size_t)length cells:(uint32_t)cells slot:(Slot *)slot {
    NSData *key = [NSData dataWithBytes:text length:length];
    NSValue *known = _icons[key];

    if (known) {
        [known getValue:slot size:sizeof *slot];
        return YES;
    }

    *slot = (Slot){.kind = KIND_MASK, .ready = true};
    uint32_t width = cells * _cellWidth + 2 * _margin;

    if (_full || !reserve(&_masks, width, _cellHeight, slot)) {
        return NO;
    }

    NSImage *image = load_icon(text, length);
    size_t count = (size_t)width * _cellHeight;
    NSMutableData *pixels = [NSMutableData dataWithLength:count * 4];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(pixels.mutableBytes, width, _cellHeight, 8, width * 4, space,
                                                 (CGBitmapInfo)kCGImageAlphaPremultipliedLast);

    if (image && context) {
        double size = _cellHeight * 0.7;
        NSRect box = NSMakeRect((width - size) / 2, (_cellHeight - size) / 2, size, size);
        [NSGraphicsContext saveGraphicsState];
        NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
        [image drawInRect:box];
        [NSGraphicsContext restoreGraphicsState];
    }

    unsigned char *bytes = pixels.mutableBytes;
    remove_color(bytes, count);

    [_masks.texture replaceRegion:MTLRegionMake2D(slot->x, slot->y, width, _cellHeight)
                      mipmapLevel:0
                        withBytes:bytes
                      bytesPerRow:width];
    CGContextRelease(context);
    CGColorSpaceRelease(space);
    _icons[key] = [NSValue value:slot withObjCType:@encode(Slot)];

    return YES;
}

@end
