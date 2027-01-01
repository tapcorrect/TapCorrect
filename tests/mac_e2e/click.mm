// Clicks with the left button at a place of the screen, or scrolls there:
// click <x> <y> [scroll]. For the throwaway Mac run.sh types on.
#import <ApplicationServices/ApplicationServices.h>

#include <cstdlib>
#include <cstring>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 3 || getenv("CI") == nullptr)
        return 2;
    const CGPoint at = CGPointMake(atof(argv[1]), atof(argv[2]));
    auto post = [at](CGEventType type)
    {
        CGEventRef event = CGEventCreateMouseEvent(nullptr, type, at, kCGMouseButtonLeft);
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        usleep(80'000);
    };
    post(kCGEventMouseMoved);
    if (argc > 3 && strcmp(argv[3], "scroll") == 0)
    {
        CGEventRef event = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine, 1, -2);
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        return 0;
    }
    post(kCGEventLeftMouseDown);
    post(kCGEventLeftMouseUp);
    return 0;
}
