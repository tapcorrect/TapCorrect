#include "input_controller.h"

#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>
#import <os/log.h>

#include <algorithm>
#include <memory>
#include <string>

#include "../common/star_hint.h"
#include "bar_window.h"
#include "key_handler.h"
#include "mac_host.h"
#include "mac_keyboard.h"
#include "mac_removal.h"
#include "mac_session.h"
#include "mac_updater.h"
#include "star_hint_file.h"
#include "system_accent_mac.h"

namespace
{
    // Ctrl tapped on its own (pressed and released within this time, no
    // other key between) takes the right word.
    constexpr NSTimeInterval kTapSeconds = 0.3;

    std::wstring ToWide(NSString *text)
    {
        std::wstring wide(text.length, L'\0');
        for (NSUInteger i = 0; i < text.length; ++i)
            wide[i] = [text characterAtIndex:i];
        return wide;
    }
    NSString *ToNSString(const std::wstring &text)
    {
        std::u16string units(text.begin(), text.end());
        return [NSString stringWithCharacters:reinterpret_cast<const unichar *>(units.data()) length:units.size()];
    }

    class MacField;

    // The one session of this process, for every app and field.
    struct Shared
    {
        Shared();
        MacHost host;
        TypingSession session{ host };
        BarWindow bar;
        MacField *focused = nullptr;
        NSTimeInterval lastKey = 0; // since the Mac started
        // The clicks and scrolls in other apps.
        id mouse = nil;
    };
    Shared &TheShared()
    {
        static Shared *shared = new Shared();
        return *shared;
    }

    // A key as KeyHandler sees it. Option is no shortcut here: with it the
    // Mac's keyboards type characters ("@" on a German one).
    KeyEvent Map(NSEvent *event)
    {
        KeyEvent key;
        const NSEventModifierFlags held = event.modifierFlags;
        const bool command = (held & NSEventModifierFlagCommand) != 0;
        const bool control = (held & NSEventModifierFlagControl) != 0;
        if (command && !control)
        {
            NSString *letter = event.charactersIgnoringModifiers.lowercaseString;
            if ([letter isEqualToString:@"z"] && (held & NSEventModifierFlagShift) == 0)
                key.kind = KeyEvent::Kind::Undo;
            else if ([letter isEqualToString:@"v"])
                key.kind = KeyEvent::Kind::Paste;
            return key;
        }
        if (command || control)
            return key;
        switch (event.keyCode)
        {
        case kVK_Space:
            key.kind = KeyEvent::Kind::Space;
            return key;
        case kVK_Delete:
            // With Option a whole word goes, and only the app knows which.
            key.kind = (held & NSEventModifierFlagOption) != 0 ? KeyEvent::Kind::Move : KeyEvent::Kind::Backspace;
            return key;
        case kVK_Return:
        case kVK_ANSI_KeypadEnter:
            key.kind = KeyEvent::Kind::Enter;
            return key;
        case kVK_Escape:
            key.kind = KeyEvent::Kind::Keep;
            return key;
        case kVK_Tab:
            key.kind = KeyEvent::Kind::Text;
            key.ch = L'\t';
            return key;
        default:
            break;
        }
        NSString *typed = event.characters;
        key.kind = KeyEvent::Kind::Text;
        if (typed.length == 0)
            return key; // a dead key: nothing yet
        const unichar ch = [typed characterAtIndex:0];
        // Arrows and function keys come as characters of this private range.
        if (ch < 0x20 || ch == 0x7F || (ch >= 0xF700 && ch <= 0xF8FF))
            key.kind = KeyEvent::Kind::Move;
        else
            key.ch = static_cast<wchar_t>(ch);
        return key;
    }

    class MacField : public TextField
    {
    public:
        explicit MacField(TapCorrectInputController *controller) : _controller(controller), _keys(TheShared().session, *this) {}
        ~MacField() override { Leave(); }

        KeyHandler &Keys() { return _keys; }

        void Enter(id<IMKTextInput> client)
        {
            TheShared().focused = this;
            NSString *app = client.bundleIdentifier;
            _app = app != nil ? app.UTF8String : "";
            UseKeyboard(client);
            _keys.OnFocusChanged();
        }
        void Leave()
        {
            if (TheShared().focused != this)
                return;
            _keys.OnFocusChanged();
            TheShared().bar.Hide();
            TheShared().focused = nullptr;
        }

        // The layout the user types with, in this field.
        void UseKeyboard() { UseKeyboard(Client()); }

        // The mouse went down somewhere outside the bar: the caret may stand
        // elsewhere now, and the bar's word is no longer the one typed.
        void Clicked() { _keys.OnCaretMoved(); }
        // The text moved away under the bar; the word stays, and the next key
        // shows the bar where it is then.
        void Scrolled() { TheShared().bar.Hide(); }

        // The system protects the keyboard while a password field has it.
        bool Active() override
        {
            return TheShared().host.Settings().enabled && !IsSecureEventInputEnabled() && !TheShared().host.Excludes(_app);
        }

        bool TextBeforeCaret(size_t chars, std::wstring &text, bool &reachesStart) override
        {
            id<IMKTextInput> client = Client();
            const NSRange selection = client != nil ? client.selectedRange : NSMakeRange(NSNotFound, 0);
            if (selection.location == NSNotFound || selection.length != 0)
                return false;
            const NSUInteger length = std::min<NSUInteger>(selection.location, chars);
            reachesStart = length == selection.location;
            text.clear();
            if (length == 0)
                return true;
            NSAttributedString *before = [client attributedSubstringFromRange:NSMakeRange(selection.location - length, length)];
            // An app may give less than asked for; then its end is unknown.
            if (before == nil || before.length != length)
                return false;
            text = ToWide(before.string);
            return true;
        }

        bool ReplaceBeforeCaret(size_t count, const std::wstring &text, size_t hidden) override
        {
            id<IMKTextInput> client = Client();
            const NSRange selection = client != nil ? client.selectedRange : NSMakeRange(NSNotFound, 0);
            if (hidden != 0 || selection.location == NSNotFound || selection.length != 0 || selection.location < count)
                return false;
            [client insertText:ToNSString(text) replacementRange:NSMakeRange(selection.location - count, count)];
            return true;
        }

        bool BackspaceReachesApp() override { return true; }

        void ShowBar(const TypingSession::Bar &bar) override
        {
            const LinuxSettings &settings = TheShared().host.Settings();
            if (!settings.bar)
            {
                HideBar();
                return;
            }
            id<IMKTextInput> client = Client();
            const NSRect caret = CaretRect(client);
            if (!OnScreen(caret))
            {
                HideBar();
                return;
            }
            TheShared().bar.Show(bar, BarLook::Resolve(settings.look, SystemIsDark(), SystemAccent()), settings.opacity, settings.compact,
                settings.highlightMargin, caret);
        }
        void HideBar() override { TheShared().bar.Hide(); }

    private:
        static void UseKeyboard(id<IMKTextInput> client)
        {
            if (NSString *layout = MacKeyboard::Identifier())
                [client overrideKeyboardWithKeyboardNamed:layout];
            TheShared().session.SetKeyboardLayout(MacKeyboard::Rows());
        }

        // Whether an app's answer is a place at all: as high as a line can be,
        // and on a screen. Chromium says "nowhere" with the screen's corner
        // and a height just above zero.
        static bool OnScreen(NSRect rect)
        {
            if (rect.size.height < 1)
                return false;
            const NSPoint middle = NSMakePoint(NSMinX(rect), NSMidY(rect));
            for (NSScreen *screen in NSScreen.screens)
                if (NSPointInRect(middle, screen.frame))
                    return true;
            return false;
        }

        // Where the caret is on the screen; an empty rect when the app doesn't
        // say. At the end of the text there is no character to ask for, and apps
        // differ in what they answer then: the caret itself, the character
        // after it, then the end of the one before it.
        static NSRect CaretRect(id<IMKTextInput> client)
        {
            const NSRange selection = client != nil ? client.selectedRange : NSMakeRange(NSNotFound, 0);
            if (selection.location == NSNotFound)
                return NSZeroRect;
            const auto placeOf = [client](NSUInteger location, NSUInteger length)
            {
                NSRange actual = NSMakeRange(NSNotFound, 0);
                const NSRect rect = [client firstRectForCharacterRange:NSMakeRange(location, length) actualRange:&actual];
                NoteAnswer("first rect", location, length, rect);
                return rect;
            };
            const auto lineOf = [client](NSUInteger location)
            {
                NSRect rect = NSZeroRect;
                [client attributesForCharacterIndex:location lineHeightRectangle:&rect];
                NoteAnswer("line height", location, 0, rect);
                return rect;
            };
            NSRect caret = placeOf(selection.location, 0);
            if (OnScreen(caret))
                return caret;
            caret = lineOf(selection.location);
            if (OnScreen(caret))
                return caret;
            if (selection.location == 0)
                return NSZeroRect;
            caret = placeOf(selection.location - 1, 1);
            if (OnScreen(caret))
                return NSMakeRect(NSMaxX(caret), NSMinY(caret), 0, NSHeight(caret));
            caret = lineOf(selection.location - 1);
            if (OnScreen(caret))
                return caret;
            // Firefox counts from the caret: its 0 is where the caret stands.
            caret = lineOf(0);
            return OnScreen(caret) ? caret : NSZeroRect;
        }

        // For the system log, at the level that is only kept in memory:
        // numbers, never any text.
        static void NoteAnswer(const char *asked, NSUInteger location, NSUInteger length, NSRect rect)
        {
            os_log_info(OS_LOG_DEFAULT, "caret: %{public}s of %lu+%lu is %.0f %.0f %.0f %.0f", asked, (unsigned long)location,
                (unsigned long)length, rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
        }

        id<IMKTextInput> Client() const { return (id<IMKTextInput>)[_controller client]; }

        __weak TapCorrectInputController *_controller;
        std::string _app; // its bundle identifier
        KeyHandler _keys;
    };

    Shared::Shared()
        : bar([](int index)
              {
                  if (TheShared().focused != nullptr)
                      TheShared().focused->Keys().OnBarClick(index);
              })
    {
        // Mouse events only, which need no permission; keys never come here.
        mouse = [NSEvent addGlobalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown | NSEventMaskScrollWheel
                                                       handler:^(NSEvent *event) {
            MacField *field = TheShared().focused;
            if (field == nullptr)
                return;
            if (event.type == NSEventTypeScrollWheel)
                field->Scrolled();
            else
                field->Clicked();
        }];
    }
}

void StartTyping()
{
    MacSession::AdoptLanguage();
    // Chosen while a field has the focus, a layout counts there at once.
    MacKeyboard::Watch([] {
        if (TheShared().focused != nullptr)
            TheShared().focused->UseKeyboard();
    });
    TheShared().session.EnsureDictionariesLoaded();
    MacRemoval::Watch();
    MacUpdater::StartChecking(^{ return NSProcessInfo.processInfo.systemUptime - TheShared().lastKey; });
}

@implementation TapCorrectInputController
{
    std::unique_ptr<MacField> _field;
    NSTimeInterval _controlDown; // 0: not held, or another key since
}

- (instancetype)initWithServer:(IMKServer *)server delegate:(id)delegate client:(id)client
{
    self = [super initWithServer:server delegate:delegate client:client];
    if (self != nil)
        _field = std::make_unique<MacField>(self);
    return self;
}

- (void)activateServer:(id)sender
{
    [super activateServer:sender];
    if (_field)
        _field->Enter((id<IMKTextInput>)sender);
}

- (void)deactivateServer:(id)sender
{
    if (_field)
        _field->Leave();
    [super deactivateServer:sender];
}

// The menu of the input source: on or off, and the settings window. The
// lines of the star hint come after a week (common/star_hint.h).
- (NSMenu *)menu
{
    const bool german = MacSession::German();
    NSMenu *menu = [[NSMenu alloc] init];
    NSMenuItem *enabled = [menu addItemWithTitle:german ? @"Aktiviert" : @"Enabled" action:@selector(toggleEnabled:) keyEquivalent:@""];
    enabled.state = TheShared().host.Settings().enabled ? NSControlStateValueOn : NSControlStateValueOff;
    [menu addItemWithTitle:german ? @"Einstellungen..." : @"Settings..." action:@selector(showPreferences:) keyEquivalent:@""];
    const long long now = StarHintFile::Now();
    StarHintFile::NoteStart(now);
    if (StarHintFile::IsWeekOver(now))
    {
        [menu addItem:NSMenuItem.separatorItem];
        [menu addItemWithTitle:german ? @"Kaffee spendieren" : @"Buy me a coffee" action:@selector(openCoffee:) keyEquivalent:@""];
        if (StarHintFile::IsDue(now))
            [menu addItemWithTitle:german ? @"Stern auf GitHub" : @"Star on GitHub" action:@selector(openStar:) keyEquivalent:@""];
    }
    return menu;
}

- (void)toggleEnabled:(id)sender
{
    LinuxSettings settings = TheShared().host.Settings();
    settings.enabled = !settings.enabled;
    settings.Save(LinuxPaths::SettingsFile());
    TheShared().bar.Hide();
}

// The name InputMethodKit has for it.
- (void)showPreferences:(id)sender
{
    NSURL *app = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:@"com.tapcorrect.TapCorrect"];
    if (app != nil)
        [NSWorkspace.sharedWorkspace openApplicationAtURL:app
                                            configuration:[NSWorkspaceOpenConfiguration configuration]
                                        completionHandler:nil];
}

- (void)openCoffee:(id)sender
{
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@(StarHint::CoffeeUrl(MacSession::German()))]];
}

- (void)openStar:(id)sender
{
    StarHintFile::SetAnswered();
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@(StarHint::kUrl)]];
}

- (NSUInteger)recognizedEvents:(id)sender
{
    return NSEventMaskKeyDown | NSEventMaskFlagsChanged;
}

// YES: the app doesn't get the key.
- (BOOL)handleEvent:(NSEvent *)event client:(id)sender
{
    if (!_field || event == nil)
        return NO;
    TheShared().lastKey = NSProcessInfo.processInfo.systemUptime;
    if (event.type == NSEventTypeFlagsChanged)
    {
        const NSEventModifierFlags held = event.modifierFlags & NSEventModifierFlagDeviceIndependentFlagsMask;
        if (held == NSEventModifierFlagControl)
        {
            _controlDown = event.timestamp;
            return NO;
        }
        const bool tapped = held == 0 && _controlDown != 0 && event.timestamp - _controlDown <= kTapSeconds;
        _controlDown = 0;
        if (tapped)
        {
            KeyEvent take;
            take.kind = KeyEvent::Kind::TakeRight;
            _field->Keys().OnKey(take);
        }
        return NO;
    }
    if (event.type != NSEventTypeKeyDown)
        return NO;
    _controlDown = 0;
    return _field->Keys().OnKey(Map(event));
}

@end
