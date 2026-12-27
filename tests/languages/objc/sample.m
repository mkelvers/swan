#import <Foundation/Foundation.h>
#import "shape.h"

#define LIMIT 20

@class Canvas;

typedef enum { SideLeft, SideRight } Side;
typedef void (^Answer)(NSString *text, NSError *_Nullable error);

@protocol Drawing <NSObject>
- (void)drawOn:(Canvas *)canvas;
@optional
@property(nonatomic, readonly) CGFloat width;
@end

@interface Shape : NSObject <Drawing>
@property(nonatomic, copy, nullable) NSString *name;
@property(weak, getter=theParent) id<Drawing> parent;
+ (instancetype)shapeNamed:(NSString *)name;
- (BOOL)isEqual:(id)other;
@end

@interface Shape (Loading)
- (void)loadFrom:(NSURL *)url then:(Answer)answer;
@end

@implementation Shape {
    NSMutableArray<NSString *> *_parts;
    int _count;
}

@synthesize name = _name;
@dynamic width;

+ (instancetype)shapeNamed:(NSString *)name {
    Shape *shape = [[self alloc] init];
    shape.name = name;

    return shape;
}

- (void)drawOn:(Canvas *)canvas {
    @autoreleasepool {
        for (NSString *part in _parts) {
            NSLog(@"%@ %d", part, _count);
        }
    }

    @synchronized(self) {
        _count++;
    }
}

- (BOOL)isEqual:(id)other {
    // The same object is always equal.
    if (other == self) {
        return YES;
    }

    return [other isKindOfClass:[Shape class]] && [other respondsToSelector:@selector(name)];
}

- (void)loadFrom:(NSURL *)url then:(Answer)answer {
    __weak Shape *weak = self;
    NSDictionary *options = @{@"limit" : @(LIMIT), @"on" : @YES, @"sizes" : @[ @1, @2.5 ]};
    dispatch_async(dispatch_get_main_queue(), ^{
        @try {
            [weak setName:options[@"on"]];
            answer(@"done", nil);
        } @catch (NSException *exception) {
            answer(@"", [NSError errorWithDomain:@"shape" code:1 userInfo:nil]);
        } @finally {
            CFTypeRef reference = (__bridge CFTypeRef)url;
            (void)reference;
        }
    });
}

@end
