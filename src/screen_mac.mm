// SPDX-License-Identifier: GPL-2.0-or-later
#include "screen_mac.h"
#import <AppKit/AppKit.h>

struct Capture { id monitor; bool mouse; bool live = true; double x = 0, y = 0; };

// Modifiers only report that something changed; the low bits tell which side is down.
static NSUInteger sideMask(int code)
{
    switch (code) {
    case 59: return 0x1;                        // left control
    case 56: return 0x2;                        // left shift
    case 60: return 0x4;                        // right shift
    case 55: return 0x8;                        // left command
    case 54: return 0x10;                       // right command
    case 58: return 0x20;                       // left option
    case 61: return 0x40;                       // right option
    case 62: return 0x2000;                     // right control
    default: return 0;
    }
}

void *macCapture(std::function<void(int, unsigned, bool)> key, std::function<void(int, int)> move)
{
    auto *c = new Capture{nil, bool(move)};     // freed in macRelease
    NSEventMask mask = NSEventMaskKeyDown | NSEventMaskKeyUp | NSEventMaskFlagsChanged;
    if (move)
        mask |= NSEventMaskMouseMoved | NSEventMaskLeftMouseDragged | NSEventMaskRightMouseDragged | NSEventMaskOtherMouseDragged;
    id m = [NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent *(NSEvent *e) {
        if (!c->live)
            return e;
        const int code = e.type == NSEventTypeKeyDown || e.type == NSEventTypeKeyUp || e.type == NSEventTypeFlagsChanged ? e.keyCode : 0;
        switch (e.type) {
        case NSEventTypeKeyDown:
        case NSEventTypeKeyUp: {
            NSString *s = e.characters.length ? e.characters : e.charactersIgnoringModifiers;
            key(code, s.length ? [s characterAtIndex:0] : 0, e.type == NSEventTypeKeyDown);
            return nil;
        }
        case NSEventTypeFlagsChanged:
            if (const NSUInteger side = sideMask(code))
                key(code, 0, e.modifierFlags & side);
            else if (code == 57) {              // Caps Lock: one event for each press
                key(code, 0, true);
                key(code, 0, false);
            }
            return e;                           // Qt keeps track of these; ScreenView ignores its copy
        default: {
            c->x += e.deltaX;
            c->y += e.deltaY;
            const int dx = int(c->x), dy = int(c->y);
            c->x -= dx;
            c->y -= dy;
            if (dx || dy)
                move(dx, dy);
            return nil;
        }
        }
    }];
    c->monitor = [m retain];
    if (c->mouse)
        CGAssociateMouseAndMouseCursorPosition(false);
    return c;
}

void macRelease(void *capture)
{
    auto *c = static_cast<Capture *>(capture);
    if (!c)
        return;
    c->live = false;
    if (c->mouse)
        CGAssociateMouseAndMouseCursorPosition(true);
    // later: this may be called from inside the monitor's own handler
    dispatch_async(dispatch_get_main_queue(), ^{
        if (c->monitor) {
            [NSEvent removeMonitor:c->monitor];
            [c->monitor release];
        }
        delete c;
    });
}
