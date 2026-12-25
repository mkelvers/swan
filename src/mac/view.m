#import "view.h"

#import <QuartzCore/CAMetalLayer.h>

#include "app.h"
#include "text/unicode.h"
#include "view/theme.h"

// Input methods count in UTF-16 units and the app counts in bytes. These convert
// within the short stretch of text the app hands out around the cursor.

static NSUInteger units_in(const char *text, size_t length) {
    NSUInteger units = 0;
    size_t size;

    for (size_t i = 0; i < length; i += size) {
        units += unicode_decode(text + i, length - i, &size) > 0xFFFF ? 2 : 1;
    }

    return units;
}

static size_t bytes_in(const char *text, size_t length, NSUInteger units) {
    size_t offset = 0;
    size_t size;

    while (offset < length && units > 0) {
        NSUInteger taken = unicode_decode(text + offset, length - offset, &size) > 0xFFFF ? 2 : 1;
        units -= MIN(units, taken);
        offset += size;
    }

    return offset;
}

@implementation EditorView {
    Renderer *_renderer;
    CAMetalLayer *_metalLayer;
    BOOL _connected; // AppKit reports sizes while the window is still being made.
    BOOL _reported;  // The input system left the current key to the editor.
}

- (instancetype)initWithRenderer:(Renderer *)renderer {
    self = [super initWithFrame:NSMakeRect(0, 0, 900, 640)];
    _renderer = renderer;
    self.wantsLayer = YES;
    self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
    [self registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
    NSTrackingAreaOptions options = NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect;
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

// AppKit's usual updateLayer is never called for a Metal layer, but this is.
- (void)displayLayer:(CALayer *)layer {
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

- (void)syncWithWindow {
    _connected = YES;
    CGFloat scale = self.window ? self.window.backingScaleFactor : 2;
    _metalLayer.contentsScale = scale;
    NSAppearanceName name =
        [self.effectiveAppearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
    bool dark = [name isEqualToString:NSAppearanceNameDarkAqua];
    uint32_t color = theme_for(dark)->background;
    self.window.backgroundColor = [NSColor colorWithSRGBRed:(CGFloat)(color >> 24) / 255
                                                      green:(CGFloat)(color >> 16 & 0xFF) / 255
                                                       blue:(CGFloat)(color >> 8 & 0xFF) / 255
                                                      alpha:1];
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

// Commands from the menu. The standard names make them work in system dialogs too.

- (void)runCommand:(NSMenuItem *)item {
    app_command((Command)item.tag);
}

- (void)undo:(id)sender {
    app_command(COMMAND_UNDO);
}

- (void)redo:(id)sender {
    app_command(COMMAND_REDO);
}

- (void)cut:(id)sender {
    app_command(COMMAND_CUT);
}

- (void)copy:(id)sender {
    app_command(COMMAND_COPY);
}

- (void)paste:(id)sender {
    app_command(COMMAND_PASTE);
}

- (void)selectAll:(id)sender {
    app_command(COMMAND_SELECT_ALL);
}

// Keyboard

static uint32_t character_of(NSEvent *event, NSEventModifierFlags flags) {
    NSString *typed = [event charactersByApplyingModifiers:flags].lowercaseString;

    return typed.length ? [typed characterAtIndex:0] : 0;
}

static uint32_t key_of(NSEvent *event) {
    switch (event.keyCode) {
    case 123:
        return KEY_LEFT;
    case 124:
        return KEY_RIGHT;
    case 125:
        return KEY_DOWN;
    case 126:
        return KEY_UP;
    case 115:
        return KEY_HOME;
    case 119:
        return KEY_END;
    case 116:
        return KEY_PAGE_UP;
    case 121:
        return KEY_PAGE_DOWN;
    case 51:
        return KEY_BACKSPACE;
    case 117:
        return KEY_DELETE;
    case 36:
    case 76:
        return KEY_ENTER;
    case 48:
        return KEY_TAB;
    case 53:
        return KEY_ESCAPE;
    default: {
        // Some layouts have other letters while Command is held, so that shortcuts
        // work with a Russian or Greek keyboard. Control needs those letters too.
        uint32_t key = character_of(event, event.modifierFlags & NSEventModifierFlagCommand);
        bool foreign = key > 0x7F && event.modifierFlags & NSEventModifierFlagControl;

        return foreign ? character_of(event, NSEventModifierFlagCommand) : key;
    }
    }
}

// The sign a key types with the modifiers being held. Nordic keyboards need Option
// for [ and ], so there the modifiers belong to the sign and not to the shortcut.
static uint32_t sign_of(NSEvent *event) {
    NSEventModifierFlags typing = NSEventModifierFlagShift | NSEventModifierFlagOption;
    uint32_t sign = character_of(event, event.modifierFlags & typing);

    return [NSCharacterSet.letterCharacterSet longCharacterIsMember:sign] ? 0 : sign;
}

static unsigned modifiers_of(NSEvent *event) {
    NSEventModifierFlags flags = event.modifierFlags;
    unsigned modifiers = 0;
    modifiers |= flags & NSEventModifierFlagShift ? MODIFIER_SHIFT : 0;
    modifiers |= flags & NSEventModifierFlagControl ? MODIFIER_CONTROL : 0;
    modifiers |= flags & NSEventModifierFlagOption ? MODIFIER_OPTION : 0;
    modifiers |= flags & NSEventModifierFlagCommand ? MODIFIER_COMMAND : 0;

    return modifiers;
}

// Runs the shortcut for a key and says whether there was one.
static bool run_shortcut(NSEvent *event) {
    unsigned modifiers = modifiers_of(event);

    return app_key(key_of(event), modifiers) ||
           (modifiers & MODIFIER_COMMAND && app_key(sign_of(event), MODIFIER_COMMAND));
}

- (void)keyDown:(NSEvent *)event {
    [NSCursor setHiddenUntilMouseMoves:YES];
    bool command = event.modifierFlags & NSEventModifierFlagCommand;

    // While text is being composed, every key goes to the input method first. After a
    // dead key it may accept the accent and leave the key itself to the editor.
    if ([self hasMarkedText]) {
        _reported = NO;
        [self interpretKeyEvents:@[ event ]];

        if (![self hasMarkedText] && (_reported || command)) {
            run_shortcut(event);
        }

        return;
    }

    if (run_shortcut(event)) {
        return;
    }

    if (command) {
        [super keyDown:event];
        return;
    }

    [self interpretKeyEvents:@[ event ]];
}

// The input system also reports keys as commands. keyDown handles those.
- (void)doCommandBySelector:(SEL)selector {
    _reported = YES;
}

// Input methods

static NSString *plain_text(id string) {
    return [string isKindOfClass:NSAttributedString.class] ? [string string] : string;
}

// Turns a range from the input system into offsets in the document.
static bool document_range(NSRange range, size_t *start, size_t *end) {
    InputContext context = app_input_context();

    if (range.location == NSNotFound || range.location < context.base) {
        return false;
    }

    NSUInteger units = range.location - context.base;
    size_t from = bytes_in(context.text, context.length, units);
    *start = context.base + from;
    *end = *start + bytes_in(context.text + from, context.length - from, range.length);

    return true;
}

- (void)insertText:(id)string replacementRange:(NSRange)range {
    NSData *text = [plain_text(string) dataUsingEncoding:NSUTF8StringEncoding allowLossyConversion:YES];
    size_t start = NO_REPLACEMENT;
    size_t end = NO_REPLACEMENT;

    if (![self hasMarkedText]) {
        document_range(range, &start, &end);
    }

    app_text(text.bytes, text.length, start, end);
}

- (void)setMarkedText:(id)string selectedRange:(NSRange)selected replacementRange:(NSRange)range {
    NSString *text = plain_text(string);
    NSData *bytes = [text dataUsingEncoding:NSUTF8StringEncoding allowLossyConversion:YES];
    NSUInteger cursor = MIN(selected.location == NSNotFound ? text.length : NSMaxRange(selected), text.length);
    size_t start;
    size_t end;

    if (![self hasMarkedText] && document_range(range, &start, &end) && end > start) {
        app_text("", 0, start, end);
    }

    app_compose(bytes.bytes, bytes.length, bytes_in(bytes.bytes, bytes.length, cursor));
}

- (void)unmarkText {
    InputContext context = app_input_context();

    if (context.composition->length > 0) {
        NSData *text = [NSData dataWithBytes:context.composition->text length:context.composition->length];
        app_text(text.bytes, text.length, NO_REPLACEMENT, NO_REPLACEMENT);
    }
}

- (BOOL)hasMarkedText {
    return app_input_context().composition->length > 0;
}

- (NSRange)markedRange {
    InputContext context = app_input_context();

    if (context.composition->length == 0) {
        return NSMakeRange(NSNotFound, 0);
    }

    return NSMakeRange(context.base + units_in(context.text, context.selection_start),
                       units_in(context.composition->text, context.composition->length));
}

- (NSRange)selectedRange {
    InputContext context = app_input_context();
    NSUInteger start = context.base + units_in(context.text, context.selection_start);

    if (context.composition->length > 0) {
        return NSMakeRange(start + units_in(context.composition->text, context.composition->cursor), 0);
    }

    size_t selected = context.selection_end - context.selection_start;

    return NSMakeRange(start, units_in(context.text + context.selection_start, selected));
}

- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actual {
    size_t start;
    size_t end;

    if ([self hasMarkedText] || !document_range(range, &start, &end) || end == start) {
        return nil;
    }

    InputContext context = app_input_context();
    NSString *text = [[NSString alloc] initWithBytes:context.text + (start - context.base)
                                              length:end - start
                                            encoding:NSUTF8StringEncoding];

    if (text && actual) {
        *actual = NSMakeRange(range.location, text.length);
    }

    return text ? [[NSAttributedString alloc] initWithString:text] : nil;
}

- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText {
    return @[];
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual {
    Box box = app_cursor_box();
    NSRect local = NSMakeRect((CGFloat)box.x, (CGFloat)box.y, (CGFloat)box.width, (CGFloat)box.height);

    return [self.window convertRectToScreen:[self convertRect:local toView:nil]];
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    return NSNotFound;
}

// Mouse

- (NSPoint)pointOf:(NSEvent *)event {
    return [self convertPoint:event.locationInWindow fromView:nil];
}

- (void)mouseDown:(NSEvent *)event {
    // Clicking elsewhere accepts what is being composed, as in other Mac apps.
    [self unmarkText];
    [self.inputContext discardMarkedText];
    NSPoint point = [self pointOf:event];
    app_mouse_down((float)point.x, (float)point.y, (int)event.clickCount,
                   event.modifierFlags & NSEventModifierFlagShift);
}

- (void)mouseDragged:(NSEvent *)event {
    NSPoint point = [self pointOf:event];
    app_mouse_drag((float)point.x, (float)point.y);
}

- (void)mouseUp:(NSEvent *)event {
    app_mouse_up();
}

- (void)mouseMoved:(NSEvent *)event {
    NSPoint point = [self pointOf:event];
    bool text = app_over_text((float)point.x, (float)point.y) && NSPointInRect(point, self.bounds);
    [text ? NSCursor.IBeamCursor : NSCursor.arrowCursor set];
}

- (void)scrollWheel:(NSEvent *)event {
    CGFloat x = event.scrollingDeltaX;
    CGFloat y = event.scrollingDeltaY;

    // A mouse wheel counts in lines and a trackpad in points.
    if (!event.hasPreciseScrollingDeltas) {
        x *= 20;
        y *= 20;
    }

    // Fingers never move perfectly straight, so follow only the main direction.
    if (fabs(x) > fabs(y)) {
        y = 0;
    } else {
        x = 0;
    }

    app_scroll((float)-x, (float)-y);
}

// Files dropped on the window

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return NSDragOperationCopy;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSURL *url = [NSURL URLFromPasteboard:sender.draggingPasteboard];

    if (!url.isFileURL) {
        return NO;
    }

    app_open(url.fileSystemRepresentation);

    return YES;
}

@end
