#import <Cocoa/Cocoa.h>
#include "NativeDialog.h"

namespace Chroma {

std::string PickFolderDialog(const std::string& initialDir, const std::string& title) {
    __block std::string result;
    void (^run)(void) = ^{
        @autoreleasepool {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            panel.canChooseDirectories = YES;
            panel.canChooseFiles = NO;
            panel.allowsMultipleSelection = NO;
            panel.canCreateDirectories = NO;
            panel.title = [NSString stringWithUTF8String:title.c_str()];
            panel.prompt = @"OK";
            if (!initialDir.empty()) {
                panel.directoryURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:initialDir.c_str()] isDirectory:YES];
            }
            [NSApp activateIgnoringOtherApps:YES];
            if ([panel runModal] == NSModalResponseOK) {
                NSURL* url = panel.URL;
                if (url) result = [[url path] UTF8String];
            }
        }
    };
    if ([NSThread isMainThread]) run();
    else dispatch_sync(dispatch_get_main_queue(), run);
    return result;
}

} // namespace Chroma
