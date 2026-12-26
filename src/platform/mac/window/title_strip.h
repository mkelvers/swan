#pragma once

#import <AppKit/AppKit.h>

// What is behind the title bar, so that the sidebar reaches the top of the window.
@interface TitleStrip : NSView
- (void)showSidebar:(float)width dark:(bool)dark;
@end
