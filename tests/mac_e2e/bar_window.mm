// Prints where TapCorrect's suggestion bar is on the screen: "x y width
// height" for each of its visible windows, nothing when there is none.
// "watch <seconds>": looks the whole time and prints "stayed", or how often
// and how long it was gone.
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

static NSArray<NSValue *> *Windows()
{
    NSMutableArray<NSValue *> *found = [NSMutableArray array];
    NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary *window in windows)
    {
        if (![window[(__bridge NSString *)kCGWindowOwnerName] isEqual:@"TapCorrect"])
            continue;
        CGRect at = CGRectZero;
        CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)window[(__bridge NSString *)kCGWindowBounds], &at);
        [found addObject:[NSValue valueWithRect:NSRectFromCGRect(at)]];
    }
    return found;
}

static void Watch(double seconds)
{
    if (Windows().count == 0)
    {
        printf("no bar\n");
        return;
    }
    const NSTimeInterval end = NSProcessInfo.processInfo.systemUptime + seconds;
    NSTimeInterval goneSince = 0, longest = 0;
    int gone = 0, looks = 0;
    NSMutableSet *places = [NSMutableSet set];
    for (NSTimeInterval now = 0; now < end; ++looks)
    {
        @autoreleasepool
        {
            NSArray<NSValue *> *windows = Windows();
            now = NSProcessInfo.processInfo.systemUptime;
            if (windows.count > 0)
            {
                [places addObject:windows.firstObject];
                goneSince = 0;
            }
            else
            {
                if (goneSince == 0)
                {
                    goneSince = now;
                    ++gone;
                }
                longest = MAX(longest, now - goneSince);
            }
        }
        [NSThread sleepForTimeInterval:0.001];
    }
    if (gone == 0)
        printf("stayed\n");
    else
        printf("gone %d times, up to %.0f ms\n", gone, longest * 1000);
    fprintf(stderr, "%d looks, %lu places\n", looks, static_cast<unsigned long>(places.count));
}

int main(int argc, char **argv)
{
    @autoreleasepool
    {
        if (argc == 3 && strcmp(argv[1], "watch") == 0)
        {
            Watch(atof(argv[2]));
            return 0;
        }
        for (NSValue *window in Windows())
        {
            const NSRect at = window.rectValue;
            printf("%.0f %.0f %.0f %.0f\n", at.origin.x, at.origin.y, at.size.width, at.size.height);
        }
    }
    return 0;
}
