#include "mac_keyboard.h"

#import <Carbon/Carbon.h>

namespace
{
    // Our own defaults: the layout's identifier ("com.apple.keylayout.German").
    NSString *const kRemembered = @"KeyboardLayout";

    NSString *IdentifierOf(TISInputSourceRef source)
    {
        return (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyInputSourceID);
    }

    // Whether this is a plain keyboard layout and no input method.
    bool IsLayout(TISInputSourceRef source)
    {
        return CFEqual(TISGetInputSourceProperty(source, kTISPropertyInputSourceType), kTISTypeKeyboardLayout);
    }

    // Whether another input source is chosen than the last time.
    bool Remember()
    {
        static NSString *last = nil;
        TISInputSourceRef source = TISCopyCurrentKeyboardInputSource();
        if (source == nullptr)
            return false;
        NSString *now = [IdentifierOf(source) copy];
        if (IsLayout(source))
            [NSUserDefaults.standardUserDefaults setObject:now forKey:kRemembered];
        CFRelease(source);
        const bool changed = ![now isEqualToString:last];
        last = now;
        return changed;
    }

    // The remembered layout while the user still has it, otherwise the one the
    // system names; the caller releases it.
    TISInputSourceRef CopyLayout()
    {
        NSString *remembered = [NSUserDefaults.standardUserDefaults stringForKey:kRemembered];
        if (remembered != nil)
        {
            NSDictionary *wanted = @{ (__bridge NSString *)kTISPropertyInputSourceID : remembered };
            NSArray *found = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)wanted, false));
            if (found.count != 0)
                return (TISInputSourceRef)CFBridgingRetain(found.firstObject);
        }
        return TISCopyCurrentKeyboardLayoutInputSource();
    }
}

void MacKeyboard::Watch(void (*changed)())
{
    Remember();
    [NSDistributedNotificationCenter.defaultCenter addObserverForName:(__bridge NSString *)kTISNotifySelectedKeyboardInputSourceChanged
                                                               object:nil
                                                                queue:NSOperationQueue.mainQueue
                                                           usingBlock:^(NSNotification *) {
                                                               // Giving a field its layout can bring this
                                                               // notification too: answering each would
                                                               // never end.
                                                               if (Remember())
                                                                   changed();
                                                           }];
}

NSString *MacKeyboard::Identifier()
{
    TISInputSourceRef source = CopyLayout();
    if (source == nullptr)
        return nil;
    NSString *identifier = [IdentifierOf(source) copy];
    CFRelease(source);
    return identifier;
}

void MacKeyboard::GiveBack()
{
    TISInputSourceRef now = TISCopyCurrentKeyboardInputSource();
    TISInputSourceRef layout = CopyLayout();
    if (now != nullptr && layout != nullptr && !IsLayout(now))
        TISSelectInputSource(layout);
    if (layout != nullptr)
        CFRelease(layout);
    if (now != nullptr)
        CFRelease(now);
}

KeyboardLayout MacKeyboard::Rows()
{
    TISInputSourceRef source = CopyLayout();
    if (source == nullptr)
        return KeyboardLayout::Qwerty();
    // The data belongs to the source, which is released at the end.
    auto data = static_cast<CFDataRef>(TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData));
    if (data == nullptr)
    {
        CFRelease(source);
        return KeyboardLayout::Qwerty();
    }
    auto layout = reinterpret_cast<const UCKeyboardLayout *>(CFDataGetBytePtr(data));
    auto row = [layout](std::initializer_list<UInt16> keys)
    {
        std::wstring text;
        for (UInt16 key : keys)
        {
            UInt32 dead = 0;
            UniChar chars[4];
            UniCharCount length = 0;
            OSStatus status = UCKeyTranslate(layout, key, kUCKeyActionDisplay, 0, LMGetKbdType(),
                kUCKeyTranslateNoDeadKeysMask, &dead, 4, &length, chars);
            text += status == noErr && length == 1 ? static_cast<wchar_t>(chars[0]) : L' ';
        }
        return text;
    };
    KeyboardLayout rows(
        row({ kVK_ANSI_Q, kVK_ANSI_W, kVK_ANSI_E, kVK_ANSI_R, kVK_ANSI_T, kVK_ANSI_Y, kVK_ANSI_U, kVK_ANSI_I, kVK_ANSI_O,
            kVK_ANSI_P, kVK_ANSI_LeftBracket, kVK_ANSI_RightBracket }),
        row({ kVK_ANSI_A, kVK_ANSI_S, kVK_ANSI_D, kVK_ANSI_F, kVK_ANSI_G, kVK_ANSI_H, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L,
            kVK_ANSI_Semicolon, kVK_ANSI_Quote }),
        row({ kVK_ANSI_Z, kVK_ANSI_X, kVK_ANSI_C, kVK_ANSI_V, kVK_ANSI_B, kVK_ANSI_N, kVK_ANSI_M, kVK_ANSI_Comma,
            kVK_ANSI_Period, kVK_ANSI_Slash }));
    CFRelease(source);
    return rows;
}
