#include "mac_session.h"

#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <cstdlib>
#include <vector>

#include "languages.h"
#include "utf8.h"

namespace
{
    // "de-DE", "zh-Hans-CN": the language, two letters for all of ours.
    NSString *First() { return NSLocale.preferredLanguages.firstObject ?: @"en"; }

    // The table's id for "de-CH"; 0 if we don't have the language.
    unsigned short IdOf(NSString *name)
    {
        NSString *code = [NSLocale componentsFromLocaleIdentifier:name][NSLocaleLanguageCode];
        auto language = Languages::FromShortCode(Utf8ToWide((code ?: @"").UTF8String));
        return language ? Languages::InfoOf(*language).windowsLanguage : 0;
    }
}

void MacSession::AdoptLanguage()
{
    NSDictionary<NSString *, NSString *> *parts = [NSLocale componentsFromLocaleIdentifier:First()];
    NSString *language = parts[NSLocaleLanguageCode] ?: @"en";
    NSString *region = parts[NSLocaleCountryCode] ?: [NSLocale.currentLocale objectForKey:NSLocaleCountryCode];
    NSString *lang = region != nil ? [NSString stringWithFormat:@"%@_%@.UTF-8", language, region] : language;
    setenv("LANG", lang.UTF8String, 1);
}

bool MacSession::German() { return [First() hasPrefix:@"de"]; }

unsigned MacSession::WrittenLanguages()
{
    std::vector<unsigned short> keyboards;
    NSDictionary *layouts = @{ (__bridge NSString *)kTISPropertyInputSourceType : (__bridge NSString *)kTISTypeKeyboardLayout };
    NSArray *enabled = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)layouts, false));
    for (id source in enabled)
    {
        // The languages it can write; the first is the one it is made for.
        auto languages = (__bridge NSArray<NSString *> *)TISGetInputSourceProperty((__bridge TISInputSourceRef)source,
            kTISPropertyInputSourceLanguages);
        if (languages.count != 0)
            keyboards.push_back(IdOf(languages.firstObject));
    }
    std::erase(keyboards, 0);
    return Languages::DetectedOn(IdOf(First()), keyboards);
}
