#import <AppKit/AppKit.h>

#include <QByteArray>

// Qt's Cocoa plugin converts text/plain to a string before publishing it.
bool writeRawClipboard(const QByteArray &bytes) {
    NSPasteboard *board = [NSPasteboard generalPasteboard];
    [board clearContents];
    NSData *data = [NSData dataWithBytes:bytes.constData() length:bytes.size()];
    return [board setData:data forType:NSPasteboardTypeString];
}
