// include/players/AgentSeatSystem.h: the part that needs Cocoa.
#include <players/AgentSeatSystem.h>
#import <Cocoa/Cocoa.h>

namespace AgentSeat::System {

bool bringToFront(int pid) {
    @autoreleasepool {
        if(!NSApp.isActive) return true;
        NSRunningApplication* game = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
        if(game == nil) return false;
        if(@available(macOS 14.0, *)) {
            [NSApp yieldActivationToApplication:game];
            return [game activateFromApplication:NSRunningApplication.currentApplication
                                         options:NSApplicationActivateAllWindows];
        }
        return [game activateWithOptions:NSApplicationActivateAllWindows];
    }
}

} // namespace AgentSeat::System
