// Prints where TapCorrect's suggestion bar is on the screen: "x y width
// height" for each of its visible windows, nothing when there is none.
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

int main()
{
    @autoreleasepool
    {
        NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
        for (NSDictionary *window in windows)
        {
            if (![window[(__bridge NSString *)kCGWindowOwnerName] isEqual:@"TapCorrect"])
                continue;
            CGRect at = CGRectZero;
            CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)window[(__bridge NSString *)kCGWindowBounds], &at);
            printf("%.0f %.0f %.0f %.0f\n", at.origin.x, at.origin.y, at.size.width, at.size.height);
        }
    }
    return 0;
}
