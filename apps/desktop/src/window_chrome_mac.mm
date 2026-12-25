#include <QtGui/qwindowdefs.h>

#import <AppKit/AppKit.h>

void configureMacWindowChrome(WId windowId) {
    NSWindow *window = reinterpret_cast<NSView *>(windowId).window;
    // Hide the native label over the mode selector, but retain the window's accessible title.
    window.titleVisibility = NSWindowTitleHidden;

    // AppKit positions the traffic lights; Qt owns the controls beneath the transparent toolbar.
    window.toolbarStyle = NSWindowToolbarStyleUnified;
    window.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
    NSToolbar *toolbar = [[NSToolbar alloc] init];
    if (@available(macOS 15.0, *))
        toolbar.allowsDisplayModeCustomization = NO;
    window.toolbar = toolbar;
    [toolbar release];
}
