#include "settings_store.h"

#include <algorithm>
#include <string>
#include <vector>

#include "../../common/star_hint.h"
#include "excluded_apps.h"
#include "learned_words.h"
#include "linux_settings.h"
#include "list_search.h"
#include "mac_session.h"
#include "star_hint_file.h"
#include "system_accent_mac.h"
#include "text_shortcuts.h"
#include "utf8.h"

namespace
{
    NSString *Text(const std::string &utf8) { return [NSString stringWithUTF8String:utf8.c_str()] ?: @""; }
    NSString *Text(const std::wstring &wide) { return Text(WideToUtf8(wide)); }
    std::wstring Wide(NSString *text) { return Utf8ToWide(text.UTF8String); }

    // What was typed into a search field, or an app's name from its bundle.
    bool Found(NSString *search, NSString *text) { return ListSearch::Matches(Wide(search), Wide(text)); }

    NSColor *ToNSColor(Bar::Color c) { return [NSColor colorWithSRGBRed:c.r / 255.0 green:c.g / 255.0 blue:c.b / 255.0 alpha:1]; }
    std::optional<Bar::Color> FromNSColor(NSColor *color)
    {
        NSColor *rgb = [color colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
        if (rgb == nil)
            return std::nullopt;
        auto channel = [](CGFloat value) { return static_cast<unsigned char>(std::clamp(value, 0.0, 1.0) * 255 + 0.5); };
        return Bar::Color{ channel(rgb.redComponent), channel(rgb.greenComponent), channel(rgb.blueComponent) };
    }

    BarLook::Look LookNow(const BarLook::Choice &choice) { return BarLook::Resolve(choice, SystemIsDark(), SystemAccent()); }

    std::wstring NameOf(const Languages::Info &info) { return MacSession::German() ? info.germanName : info.englishName; }

    // The word lists come with the input method inside this app.
    std::wstring DictionaryFolder()
    {
        return Wide([NSBundle.mainBundle.bundlePath
                   stringByAppendingPathComponent:@"Contents/Library/Input Methods/TapCorrect.app/Contents/Resources/dictionaries"]) + L"/";
    }

    LearnedWords ReadLearned()
    {
        LearnedWords words;
        words.Parse(ReadWholeFile(LinuxPaths::LearnedWordsFile()));
        return words;
    }
    UserShortcuts ReadShortcuts()
    {
        UserShortcuts user;
        user.Parse(ReadWholeFile(LinuxPaths::ShortcutsFile()));
        return user;
    }
    bool WriteShortcuts(const UserShortcuts &user) { return WriteWholeFile(LinuxPaths::ShortcutsFile(), user.Serialize()); }

    std::vector<std::string> Names(NSArray<NSString *> *identifiers)
    {
        std::vector<std::string> names;
        for (NSString *one in identifiers)
            names.push_back(one.UTF8String);
        return names;
    }
    NSArray<NSString *> *Names(const std::vector<std::string> &identifiers)
    {
        NSMutableArray<NSString *> *names = [NSMutableArray array];
        for (const std::string &one : identifiers)
            [names addObject:Text(one)];
        return names;
    }
}

@implementation TCLook
- (instancetype)initWith:(const BarLook::Look &)look
{
    self = [super init];
    _background = ToNSColor(look.palette.background);
    _border = ToNSColor(look.palette.border);
    _divider = ToNSColor(look.palette.divider);
    _text = ToNSColor(look.palette.text);
    _fill = ToNSColor(look.active.fill);
    _activeText = ToNSColor(look.active.text);
    return self;
}
@end

@implementation TCDesign
- (instancetype)initWith:(const BarLook::DesignInfo &)info look:(TCLook *)look
{
    self = [super init];
    _number = info.design;
    _name = Text(std::wstring(MacSession::German() ? info.germanName : info.name));
    _look = look;
    return self;
}
@end

@implementation TCLanguage
- (instancetype)initWith:(const Languages::Info &)info ticked:(BOOL)ticked
{
    self = [super init];
    _number = static_cast<NSInteger>(info.language);
    _name = Text(NameOf(info));
    _ticked = ticked;
    _hasSpellings = info.hasSpellings;
    return self;
}
@end

@implementation TCApp
- (instancetype)initWithName:(NSString *)name identifiers:(NSArray<NSString *> *)identifiers path:(NSString *)path excluded:(BOOL)excluded
{
    self = [super init];
    _name = [name copy];
    _identifiers = [identifiers copy];
    _path = [path copy];
    _excluded = excluded;
    return self;
}
@end

@implementation TCShortcut
- (instancetype)initWith:(const TextShortcut &)shortcut shippedWith:(const Languages::Info *)language
{
    self = [super init];
    _typed = Text(shortcut.typed);
    _expansion = Text(shortcut.expansion);
    _shipped = language != nullptr;
    if (language == nullptr)
        _note = MacSession::German() ? @"eigenes" : @"your own";
    else
        _note = [NSString stringWithFormat:MacSession::German() ? @"mitgeliefert, %@" : @"shipped, %@", Text(NameOf(*language))];
    return self;
}
@end

static NSArray<TCApp *> *FoundApps();

@implementation TCSettings
{
    LinuxSettings _settings;
    std::vector<Languages::Info> _order;
    NSArray<TCApp *> *_apps;
}

+ (BOOL)german { return MacSession::German(); }
+ (NSInteger)leastWordsOpacity { return BarLook::kLeastWords; }

- (instancetype)init
{
    self = [super init];
    MacSession::AdoptLanguage();
    StarHintFile::NoteStart(StarHintFile::Now());
    _apps = @[];
    [self reload];
    [self orderLanguages];
    return self;
}

- (void)reload { _settings = LinuxSettings::Load(LinuxPaths::SettingsFile()); }

- (void)startNewUser
{
    if (FileStamp(LinuxPaths::SettingsFile()) != 0)
        return;
    _settings.languages = MacSession::WrittenLanguages();
    if ((_settings.languages & Languages::Bit(_settings.language)) == 0)
        [self chooseTickedLanguage];
    [self save];
    [self orderLanguages];
}

- (void)save
{
    if (!_settings.Save(LinuxPaths::SettingsFile()))
        NSLog(@"TapCorrect: the settings file couldn't be written");
}

- (BOOL)enabled { return _settings.enabled; }
- (void)setEnabled:(BOOL)on { _settings.enabled = on; [self save]; }
- (BOOL)bar { return _settings.bar; }
- (void)setBar:(BOOL)on { _settings.bar = on; [self save]; }
- (BOOL)sentenceStarts { return _settings.sentenceStarts; }
- (void)setSentenceStarts:(BOOL)on { _settings.sentenceStarts = on; [self save]; }
- (BOOL)autoDetect { return _settings.autoDetect; }
- (void)setAutoDetect:(BOOL)on { _settings.autoDetect = on; [self save]; }
- (BOOL)hinglish { return _settings.hinglish; }
- (void)setHinglish:(BOOL)on { _settings.hinglish = on; [self save]; }
- (BOOL)writesShortcuts { return _settings.shortcuts; }
- (void)setWritesShortcuts:(BOOL)on { _settings.shortcuts = on; [self save]; }
- (BOOL)compact { return _settings.compact; }
- (void)setCompact:(BOOL)on { _settings.compact = on; [self save]; }
- (BOOL)highlightMargin { return _settings.highlightMargin; }
- (void)setHighlightMargin:(BOOL)on { _settings.highlightMargin = on; [self save]; }
- (NSInteger)spelling { return static_cast<NSInteger>(_settings.spelling); }
- (void)setSpelling:(NSInteger)value { _settings.spelling = Languages::SpellingFromValue(value); [self save]; }
- (NSInteger)language { return static_cast<NSInteger>(_settings.language); }
- (void)setLanguage:(NSInteger)number { _settings.language = Languages::FromValue(number); [self save]; }
- (NSInteger)backgroundOpacity { return _settings.opacity.background; }
- (void)setBackgroundOpacity:(NSInteger)percent
{
    _settings.opacity = BarLook::Limited(percent, _settings.opacity.words);
    [self save];
}
- (NSInteger)wordsOpacity { return _settings.opacity.words; }
- (void)setWordsOpacity:(NSInteger)percent
{
    _settings.opacity = BarLook::Limited(_settings.opacity.background, percent);
    [self save];
}

- (void)orderLanguages
{
    _order.assign(Languages::kTable.begin(), Languages::kTable.end());
    auto rest = std::stable_partition(_order.begin(), _order.end(),
        [&](const Languages::Info &info) { return (_settings.languages & Languages::Bit(info.language)) != 0; });
    std::sort(rest, _order.end(), [](const Languages::Info &a, const Languages::Info &b) {
        return [Text(NameOf(a)) localizedStandardCompare:Text(NameOf(b))] == NSOrderedAscending;
    });
}

- (NSArray<TCLanguage *> *)languagesMatching:(NSString *)search
{
    NSMutableArray<TCLanguage *> *found = [NSMutableArray array];
    for (const Languages::Info &info : _order)
        if (ListSearch::MatchesLanguage(Wide(search), info))
            [found addObject:[[TCLanguage alloc] initWith:info ticked:(_settings.languages & Languages::Bit(info.language)) != 0]];
    return found;
}

- (NSArray<TCLanguage *> *)tickedLanguages
{
    NSMutableArray<TCLanguage *> *ticked = [NSMutableArray array];
    for (const Languages::Info &info : Languages::kTable)
        if ((_settings.languages & Languages::Bit(info.language)) != 0)
            [ticked addObject:[[TCLanguage alloc] initWith:info ticked:YES]];
    return ticked;
}

// The language it starts with is always one of the ticked ones.
- (void)chooseTickedLanguage
{
    for (const Languages::Info &info : Languages::kTable)
        if ((_settings.languages & Languages::Bit(info.language)) != 0)
        {
            _settings.language = info.language;
            return;
        }
}

- (void)setLanguage:(NSInteger)number ticked:(BOOL)ticked
{
    const Languages::Language language = Languages::FromValue(number);
    const unsigned bit = Languages::Bit(language);
    if (ticked)
        _settings.languages |= bit;
    else if ((_settings.languages & ~bit) == 0)
        return;
    else
    {
        _settings.languages &= ~bit;
        if (_settings.language == language)
            [self chooseTickedLanguage];
    }
    [self save];
}

- (NSInteger)design { return _settings.look.design; }
- (void)setDesign:(NSInteger)number { _settings.look.design = BarLook::ToDesign(number); [self save]; }
- (TCLook *)look { return [[TCLook alloc] initWith:LookNow(_settings.look)]; }

- (NSArray<TCDesign *> *)designs
{
    NSMutableArray<TCDesign *> *designs = [NSMutableArray array];
    for (const BarLook::DesignInfo &info : BarLook::kDesigns)
    {
        BarLook::Choice choice = _settings.look;
        choice.design = info.design;
        [designs addObject:[[TCDesign alloc] initWith:info look:[[TCLook alloc] initWith:LookNow(choice)]]];
    }
    return designs;
}

- (TCProblem)problem
{
    if (_settings.look.design != BarLook::kOwn)
        return TCProblemNone;
    switch (BarLook::ProblemOf(LookNow(_settings.look)))
    {
    case BarLook::Problem::Text: return TCProblemText;
    case BarLook::Problem::Highlight: return TCProblemHighlight;
    default: return TCProblemNone;
    }
}

static BarLook::Part ToPart(TCPart part)
{
    switch (part)
    {
    case TCPartBackground: return BarLook::Part::Background;
    case TCPartText: return BarLook::Part::Text;
    case TCPartHighlight: return BarLook::Part::Highlight;
    default: return BarLook::Part::Frame;
    }
}

- (NSColor *)colorOf:(TCPart)part
{
    return ToNSColor(BarLook::ColorOf(LookNow(_settings.look), ToPart(part)));
}

- (void)setColor:(NSColor *)color of:(TCPart)part
{
    std::optional<Bar::Color> picked;
    if (color != nil)
    {
        picked = FromNSColor(color);
        // The color panel tells the color it was opened with, too.
        if (!picked || *picked == *FromNSColor([self colorOf:part]))
            return;
    }
    else if (part != TCPartHighlight && part != TCPartFrame)
        return;
    _settings.look = BarLook::WithColor(_settings.look, LookNow(_settings.look), ToPart(part), picked);
    [self save];
}

- (void)makeReadable { [self setColor:ToNSColor(BarLook::ReadableOn(_settings.look.ownBackground)) of:TCPartText]; }

- (void)findApps { _apps = FoundApps(); }

- (void)findAppsThen:(void (^)())done
{
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSArray<TCApp *> *apps = FoundApps();
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_apps = apps;
            done();
        });
    });
}

static NSArray<TCApp *> *FoundApps()
{
    const ExcludedApps excluded = ExcludedApps::Load(LinuxPaths::ExcludedAppsFile());
    NSMutableArray<TCApp *> *apps = [NSMutableArray array];
    NSMutableSet<NSString *> *seen = [NSMutableSet set];
    NSFileManager *files = NSFileManager.defaultManager;
    NSArray<NSString *> *folders = @[ @"/Applications", [NSHomeDirectory() stringByAppendingPathComponent:@"Applications"],
        @"/System/Applications" ];
    for (NSString *folder in folders)
    {
        NSMutableArray<NSString *> *places = [NSMutableArray array];
        for (NSString *name in [files contentsOfDirectoryAtPath:folder error:nil])
        {
            NSString *place = [folder stringByAppendingPathComponent:name];
            if ([name.pathExtension isEqualToString:@"app"])
                [places addObject:place];
            else // one folder deep: "Utilities", a suite's own folder
                for (NSString *inner in [files contentsOfDirectoryAtPath:place error:nil])
                    if ([inner.pathExtension isEqualToString:@"app"])
                        [places addObject:[place stringByAppendingPathComponent:inner]];
        }
        for (NSString *place in places)
        {
            NSString *identifier = [NSBundle bundleWithPath:place].bundleIdentifier;
            if (identifier == nil || [identifier hasPrefix:@"com.tapcorrect."])
                continue;
            const std::vector<std::string> ids = { ExcludedApps::Normalized(identifier.UTF8String) };
            if (ExcludedApps::IsTerminal(ids) || [seen containsObject:Text(ids[0])])
                continue;
            [seen addObject:Text(ids[0])];
            [apps addObject:[[TCApp alloc] initWithName:[files displayNameAtPath:place].stringByDeletingPathExtension
                                            identifiers:Names(ids) path:place excluded:excluded.Excludes(ids)]];
        }
    }
    auto addMissing = [&](const std::vector<ExcludedApp> &list) {
        for (const ExcludedApp &app : list)
        {
            const bool here = std::any_of(app.ids.begin(), app.ids.end(), [&](const std::string &id) { return [seen containsObject:Text(id)]; });
            if (!here)
                [apps addObject:[[TCApp alloc] initWithName:Text(app.name) identifiers:Names(app.ids) path:nil excluded:excluded.Excludes(app.ids)]];
        }
    };
    addMissing(ExcludedApps::Defaults());
    addMissing(excluded.Added());
    [apps sortUsingComparator:^(TCApp *a, TCApp *b) {
        if (a.excluded != b.excluded)
            return a.excluded ? NSOrderedAscending : NSOrderedDescending;
        return [a.name localizedStandardCompare:b.name];
    }];
    return apps;
}

- (NSArray<TCApp *> *)appsMatching:(NSString *)search
{
    return [_apps filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(TCApp *app, NSDictionary *) {
        return Found(search, app.name);
    }]];
}

// The list keeps its order until the page is opened again.
- (void)setApp:(TCApp *)app excluded:(BOOL)excluded
{
    ExcludedApps list = ExcludedApps::Load(LinuxPaths::ExcludedAppsFile());
    list.Set({ app.name.UTF8String, Names(app.identifiers) }, excluded);
    if (!list.Save(LinuxPaths::ExcludedAppsFile()))
    {
        NSLog(@"TapCorrect: the list of excluded apps couldn't be written");
        return;
    }
    NSMutableArray<TCApp *> *apps = [_apps mutableCopy];
    for (NSUInteger i = 0; i < apps.count; ++i)
        if ([apps[i].identifiers isEqualToArray:app.identifiers])
            apps[i] = [[TCApp alloc] initWithName:app.name identifiers:app.identifiers path:app.path excluded:excluded];
    _apps = apps;
}

- (BOOL)hasRemovedShortcuts { return !ReadShortcuts().removed.empty(); }

- (NSArray<TCShortcut *> *)shortcutsMatching:(NSString *)search
{
    const UserShortcuts user = ReadShortcuts();
    NSMutableArray<TCShortcut *> *found = [NSMutableArray array];
    auto add = [&](const TextShortcut &one, const Languages::Info *language) {
        if (ListSearch::Matches(Wide(search), one.typed) || ListSearch::Matches(Wide(search), one.expansion))
            [found addObject:[[TCShortcut alloc] initWith:one shippedWith:language]];
    };
    for (const TextShortcut &own : user.own)
        add(own, nullptr);
    // The shipped ones of the languages the user writes in.
    for (const Languages::Info &info : Languages::kTable)
    {
        if ((_settings.languages & Languages::Bit(info.language)) == 0)
            continue;
        for (const TextShortcut &one : LoadShortcutList(DictionaryFolder() + info.code + L"_shortcuts.txt"))
        {
            const bool own = std::any_of(user.own.begin(), user.own.end(), [&](const TextShortcut &mine) { return mine.typed == one.typed; });
            if (!own && !user.IsRemoved(one.typed))
                add(one, &info);
        }
    }
    return found;
}

- (NSString *)addShortcut:(NSString *)typed expansion:(NSString *)expansion
{
    const std::wstring lower = LowerShortcut(Wide(typed));
    if (!IsValidShortcutTyped(lower))
        return MacSession::German() ? @"Ein K\u00fcrzel hat 1 bis 20 Buchstaben, keine Ziffern oder Leerzeichen."
                                    : @"A shortcut is 1 to 20 letters, no digits or spaces.";
    if (!IsValidShortcutExpansion(Wide(expansion)))
        return MacSession::German() ? @"Gib ein, was daraus werden soll." : @"Enter what it becomes.";
    UserShortcuts user = ReadShortcuts();
    user.Set(lower, Wide(expansion));
    if (!WriteShortcuts(user))
        return MacSession::German() ? @"Konnte nicht speichern. Versuch es noch mal." : @"Couldn't save. Try again.";
    return nil;
}

- (void)removeShortcut:(TCShortcut *)shortcut
{
    UserShortcuts user = ReadShortcuts();
    user.Remove(Wide(shortcut.typed), shortcut.shipped);
    WriteShortcuts(user);
}

- (void)restoreShippedShortcuts
{
    UserShortcuts user = ReadShortcuts();
    user.removed.clear();
    WriteShortcuts(user);
}

- (NSInteger)learnedCount
{
    const LearnedWords learned = ReadLearned();
    return std::count_if(learned.Entries().begin(), learned.Entries().end(),
        [](const LearnedWords::Entry &entry) { return entry.timesKept >= LearnedWords::kTimesToLearn; });
}

- (NSArray<NSString *> *)learnedWordsMatching:(NSString *)search alphabetical:(BOOL)alphabetical
{
    NSMutableArray<NSString *> *words = [NSMutableArray array];
    const LearnedWords learned = ReadLearned();
    for (const LearnedWords::Entry &entry : learned.Entries())
        if (entry.timesKept >= LearnedWords::kTimesToLearn && ListSearch::Matches(Wide(search), entry.word))
            [words insertObject:Text(entry.word) atIndex:0]; // the newest first
    if (alphabetical)
        [words sortUsingSelector:@selector(localizedStandardCompare:)];
    return words;
}

// Forgetting appends take-back lines instead of rewriting the file: the
// input method appends to it at any moment, and an append can't lose one of
// its lines. Every casing of the word goes; nil: every word.
- (void)takeBack:(NSString *)word
{
    std::string lines;
    const LearnedWords learned = ReadLearned();
    for (const LearnedWords::Entry &entry : learned.Entries())
    {
        if (word != nil && [Text(entry.word) caseInsensitiveCompare:word] != NSOrderedSame)
            continue;
        for (int i = 0; i < entry.timesKept; ++i)
            lines += LearnedWords::TakeBackLine(entry.word);
    }
    if (!lines.empty() && !AppendToFile(LinuxPaths::LearnedWordsFile(), lines))
        NSLog(@"TapCorrect: the learned words file couldn't be written");
}
- (void)forget:(NSString *)word { [self takeBack:word]; }
- (void)forgetAll { [self takeBack:nil]; }

- (NSURL *)guideAddress
{
    return [NSURL URLWithString:MacSession::German() ? @"https://tapcorrect.com/anleitung" : @"https://tapcorrect.com/en/guide"];
}
- (NSURL *)coffeeAddress { return [NSURL URLWithString:@(StarHint::CoffeeUrl(MacSession::German()))]; }
- (NSURL *)starAddress
{
    StarHintFile::SetAnswered();
    return [NSURL URLWithString:@(StarHint::kUrl)];
}

@end
