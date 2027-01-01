// The Mac settings window's model (src/mac/app/settings_store): what it
// writes is what the input method reads. HOME must be an empty folder.
#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <string>

#include "excluded_apps.h"
#include "installed_app.h"
#include "learned_words.h"
#include "linux_settings.h"
#include "mac_session.h"
#include "settings_store.h"
#include "text_shortcuts.h"

#include <sys/xattr.h>

namespace
{
    int g_passed = 0;
    int g_failed = 0;

    void Check(const char *what, bool ok)
    {
        ok ? ++g_passed : ++g_failed;
        if (!ok)
            std::printf("FAIL  %s\n", what);
    }

    LinuxSettings Saved() { return LinuxSettings::Load(LinuxPaths::SettingsFile()); }
    TCApp *AppNamed(TCSettings *settings, NSString *name)
    {
        for (TCApp *app in [settings appsMatching:name])
            if ([app.name isEqualToString:name])
                return app;
        return nil;
    }
}

int main()
{
    @autoreleasepool
    {
        using Languages::Language;
        [NSApplication sharedApplication];
        if (FileStamp(LinuxPaths::SettingsFile()) != 0)
        {
            std::printf("There are settings already: start this with HOME at an empty folder.\n");
            return 1;
        }
        TCSettings *settings = [[TCSettings alloc] init];
        [settings startNewUser];
        Check("a new user's settings are saved", FileStamp(LinuxPaths::SettingsFile()) != 0);
        Check("with the languages of the Mac", Saved().languages == MacSession::WrittenLanguages());

        settings.enabled = NO;
        settings.bar = NO;
        settings.compact = YES;
        settings.highlightMargin = YES;
        Check("sentence starts get their capital at first", settings.sentenceStarts);
        settings.sentenceStarts = NO;
        settings.backgroundOpacity = 40;
        settings.wordsOpacity = 5;
        settings.spelling = 2;
        Check("switches are saved", !Saved().enabled && !Saved().bar && Saved().compact && Saved().highlightMargin && !Saved().sentenceStarts);
        Check("opacity is saved, words never fade out", Saved().opacity == (BarLook::Opacity{ 40, BarLook::kLeastWords }));
        Check("the spelling is saved", Saved().spelling == Languages::Spelling::British);

        const NSInteger german = static_cast<NSInteger>(Language::German);
        for (TCLanguage *one in settings.tickedLanguages)
            if (one.number != german)
            {
                [settings setLanguage:german ticked:YES];
                [settings setLanguage:one.number ticked:NO];
            }
        Check("the ticked language is the one it starts with", Saved().languages == Languages::Bit(Language::German) && Saved().language == Language::German);
        [settings setLanguage:german ticked:NO];
        Check("the last tick stays", Saved().languages == Languages::Bit(Language::German));
        Check("a language is found by its own name", [settings languagesMatching:@"Deutsch"].count == 1
            && [settings languagesMatching:@"Deutsch"].firstObject.number == german);

        Check("every design has a tile", settings.designs.count == BarLook::kDesignCount);
        settings.design = BarLook::kForest;
        Check("a design is saved", Saved().look.design == BarLook::kForest);
        [settings setColor:[settings colorOf:TCPartText] of:TCPartText];
        Check("the same color again changes nothing", Saved().look.design == BarLook::kForest);
        [settings setColor:[NSColor colorWithSRGBRed:0 green:0 blue:0 alpha:1] of:TCPartBackground];
        [settings setColor:[NSColor colorWithSRGBRed:0.1 green:0.1 blue:0.1 alpha:1] of:TCPartText];
        Check("own colors are saved as the own design", Saved().look.design == BarLook::kOwn && Saved().look.ownBackground == (Bar::Color{ 0, 0, 0 }));
        Check("unreadable text is told", settings.problem == TCProblemText);
        [settings makeReadable];
        Check("and made readable", settings.problem != TCProblemText);
        [settings setColor:nil of:TCPartHighlight];
        Check("the highlight follows the system", !Saved().look.ownHighlight.has_value());
        [settings setColor:[NSColor colorWithSRGBRed:1 green:0 blue:0 alpha:1] of:TCPartFrame];
        Check("the frame has its own color", Saved().look.ownFrame == (Bar::Color{ 255, 0, 0 }));
        [settings setColor:nil of:TCPartFrame];
        Check("and goes back to automatic", !Saved().look.ownFrame.has_value());

        [settings findApps];
        TCApp *safari = AppNamed(settings, @"Safari");
        Check("this Mac's apps are listed", safari != nil && safari.path != nil && !safari.excluded);
        Check("terminals aren't", AppNamed(settings, @"Terminal") == nil);
        Check("password managers are excluded from the start", AppNamed(settings, @"1Password") != nil && AppNamed(settings, @"1Password").excluded);
        if (safari != nil)
        {
            [settings setApp:safari excluded:YES];
            Check("an app is excluded", ExcludedApps::Load(LinuxPaths::ExcludedAppsFile()).Excludes({ "com.apple.safari" })
                && AppNamed(settings, @"Safari").excluded);
            [settings setApp:AppNamed(settings, @"Safari") excluded:NO];
            Check("and no longer", !ExcludedApps::Load(LinuxPaths::ExcludedAppsFile()).Excludes({ "com.apple.safari" }));
        }

        Check("a shortcut with a digit isn't taken", [settings addShortcut:@"a1" expansion:@"x"] != nil);
        Check("nor one that becomes nothing", [settings addShortcut:@"abc" expansion:@"  "] != nil);
        Check("a shortcut may have a single letter", [settings addShortcut:@"u" expansion:@"you"] == nil);
        Check("a shortcut is added", [settings addShortcut:@"ABC" expansion:@"alphabet"] == nil);
        NSArray<TCShortcut *> *found = [settings shortcutsMatching:@"alphabet"];
        Check("and listed", found.count == 1 && [found.firstObject.typed isEqualToString:@"abc"] && !found.firstObject.shipped);
        if (found.count == 1)
            [settings removeShortcut:found.firstObject];
        Check("and removed", [settings shortcutsMatching:@"alphabet"].count == 0);

        AppendToFile(LinuxPaths::LearnedWordsFile(), "zebra\nzebra\nzebra\nApfel\nApfel\nApfel\nonce\n");
        Check("learned words are listed, the newest first", [[settings learnedWordsMatching:@"" alphabetical:NO] isEqualToArray:@[ @"Apfel", @"zebra" ]]
            && settings.learnedCount == 2);
        Check("a learned word is found", [[settings learnedWordsMatching:@"zeb" alphabetical:YES] isEqualToArray:@[ @"zebra" ]]);
        [settings forget:@"Zebra"];
        Check("a word is forgotten in every casing", [[settings learnedWordsMatching:@"" alphabetical:YES] isEqualToArray:@[ @"Apfel" ]]);
        [settings forgetAll];
        Check("all are forgotten", settings.learnedCount == 0);

        NSURL *copy = [[NSURL fileURLWithPath:NSTemporaryDirectory()] URLByAppendingPathComponent:@"download-mark/Contents"];
        [NSFileManager.defaultManager createDirectoryAtURL:copy withIntermediateDirectories:YES attributes:nil error:nil];
        NSURL *file = [copy URLByAppendingPathComponent:@"file"];
        [NSData.data writeToURL:file atomically:NO];
        copy = copy.URLByDeletingLastPathComponent;
        auto marked = [](NSURL *place) { return getxattr(place.fileSystemRepresentation, "com.apple.quarantine", nullptr, 0, 0, 0) > 0; };
        const std::string mark = "0081;00000000;Safari;";
        for (NSURL *place in @[ copy, file ])
            setxattr(place.fileSystemRepresentation, "com.apple.quarantine", mark.data(), mark.size(), 0, 0);
        Check("a download is marked", marked(copy) && marked(file) && InstalledApp::HasDownloadMark(copy));
        InstalledApp::ClearDownloadMark(copy);
        Check("the mark is taken off everything in a copy", !marked(copy) && !marked(file) && !InstalledApp::HasDownloadMark(copy));
        [NSFileManager.defaultManager removeItemAtURL:copy error:nil];
        std::printf("Settings: %d passed, %d failed\n", g_passed, g_failed);
    }
    return g_failed == 0 ? 0 : 1;
}
