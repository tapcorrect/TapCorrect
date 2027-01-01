// What a screen reader gets to know about a program's windows: every element
// with its role, name and value, then what nobody could tell apart. A control
// without a name, and two buttons of the same name in one window.
// Usage: ax_names <process id>
#import <ApplicationServices/ApplicationServices.h>
#import <Foundation/Foundation.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace
{
    id Ask(AXUIElementRef element, NSString *what)
    {
        CFTypeRef value = nullptr;
        return AXUIElementCopyAttributeValue(element, (__bridge CFStringRef)what, &value) == kAXErrorSuccess ? CFBridgingRelease(value) : nil;
    }

    NSString *Text(AXUIElementRef element, NSString *what)
    {
        id value = Ask(element, what);
        return [value isKindOfClass:NSString.class] ? value : [value isKindOfClass:NSNumber.class] ? [value stringValue] : @"";
    }

    NSString *NameOf(AXUIElementRef element)
    {
        for (NSString *what in @[ @"AXTitle", @"AXDescription" ])
            if (NSString *text = Text(element, what); text.length != 0)
                return text;
        if (id label = Ask(element, @"AXTitleUIElement"))
            for (NSString *what in @[ @"AXValue", @"AXTitle", @"AXDescription" ])
                if (NSString *text = Text((__bridge AXUIElementRef)label, what); text.length != 0)
                    return text;
        return @"";
    }

    int problems = 0;
    std::map<std::string, int> buttons;

    void Walk(AXUIElementRef element, int depth)
    {
        NSString *role = Text(element, @"AXRole");
        NSString *subrole = Text(element, @"AXSubrole");
        NSString *name = NameOf(element);
        printf("%*s%s%s%s name='%s' value='%s'\n", depth * 2, "", role.UTF8String, subrole.length != 0 ? "/" : "", subrole.UTF8String,
            name.UTF8String, Text(element, @"AXValue").UTF8String);

        static NSSet *const controls = [NSSet setWithArray:@[ @"AXButton", @"AXCheckBox", @"AXPopUpButton", @"AXMenuButton", @"AXRadioButton",
            @"AXSlider", @"AXTextField", @"AXColorWell", @"AXLink", @"AXDisclosureTriangle" ]];
        // The buttons of a window and a scroll bar are the system's.
        static NSSet *const systems = [NSSet setWithArray:@[ @"AXCloseButton", @"AXMinimizeButton", @"AXFullScreenButton", @"AXZoomButton",
            @"AXIncrementArrow", @"AXDecrementArrow", @"AXIncrementPage", @"AXDecrementPage" ]];
        if ([controls containsObject:role] && ![systems containsObject:subrole])
        {
            if (name.length == 0)
            {
                ++problems;
                printf("PROBLEM no name: %s %s\n", role.UTF8String, subrole.UTF8String);
            }
            else if ([role isEqualToString:@"AXButton"])
                ++buttons[name.UTF8String];
        }
        if (depth < 40)
            for (id child in Ask(element, @"AXChildren"))
                Walk((__bridge AXUIElementRef)child, depth + 1);
    }
}

int main(int argc, char **argv)
{
    @autoreleasepool
    {
        AXUIElementRef app = AXUIElementCreateApplication(argc > 1 ? atoi(argv[1]) : 0);
        CFTypeRef found = nullptr;
        const AXError error = AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, &found);
        NSArray *windows = CFBridgingRelease(found);
        if (windows.count == 0)
        {
            printf("PROBLEM no window (error %d)\n", error);
            return 1;
        }
        for (id window in windows)
        {
            buttons.clear();
            Walk((__bridge AXUIElementRef)window, 0);
            for (const auto &[name, count] : buttons)
                if (count > 1)
                {
                    ++problems;
                    printf("PROBLEM %d buttons are all called '%s'\n", count, name.c_str());
                }
        }
        printf("%d problems\n", problems);
        return problems == 0 ? 0 : 1;
    }
}
