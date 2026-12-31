#pragma once

#import <AppKit/AppKit.h>

#include <stdbool.h>

// The walls in session.py have to make this false.
bool can_reach_outside(void);
// Swan would pass some things on to macOS, such as a key that it doesn't know.
void stay_inside(void);
// Such as "hide:". NULL if nothing was refused since the last call.
const char *what_was_refused(void);

// The real clipboard belongs to the user, and so does the program that keeps it.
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
