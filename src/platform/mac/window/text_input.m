#import "text_input.h"

#include "app.h"
#include "editor/text/unicode.h"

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

static NSString *plain_text(id string) {
    return [string isKindOfClass:NSAttributedString.class] ? [string string] : string;
}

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

@implementation EditorView (TextInput)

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

@end
