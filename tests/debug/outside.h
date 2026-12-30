#pragma once

#import <AppKit/AppKit.h>

#include <stdbool.h>

// Whether this program can still reach something outside its own Swan. The walls in session.py have to keep it from that.
bool can_reach_outside(void);
// From here on nothing goes to macOS that Swan would pass on to it, such as a key that it doesn't know.
void stay_inside(void);
// Such as "hide:". NULL if nothing was refused since the last call.
const char *what_was_refused(void);

// The part of a clipboard that Swan uses. The real one belongs to the user, and so does the program that keeps it.
@interface Clipboard : NSObject
@property(readonly) NSInteger changeCount;
- (NSInteger)clearContents;
- (BOOL)setString:(NSString *)string forType:(NSPasteboardType)type;
- (BOOL)setData:(NSData *)data forType:(NSPasteboardType)type;
- (NSString *)stringForType:(NSPasteboardType)type;
- (NSData *)dataForType:(NSPasteboardType)type;
- (BOOL)writeObjects:(NSArray<NSURL *> *)objects;
- (BOOL)canReadObjectForClasses:(NSArray *)classes options:(NSDictionary *)options;
- (NSArray<NSURL *> *)readObjectsForClasses:(NSArray *)classes options:(NSDictionary *)options;
@end
