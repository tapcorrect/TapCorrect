// The settings window's model: the files the input method reads
// (linux_settings.h, excluded_apps.h, learned_words.h), as plain objects
// for the window's Swift code. Every change is written at once; the input
// method picks it up at its next key.
#pragma once

#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, TCPart) { TCPartBackground, TCPartText, TCPartHighlight, TCPartFrame };
typedef NS_ENUM(NSInteger, TCProblem) { TCProblemNone, TCProblemText, TCProblemHighlight };

// Everything the bar is drawn with.
@interface TCLook : NSObject
@property(nonatomic, readonly) NSColor *background;
@property(nonatomic, readonly) NSColor *border;
@property(nonatomic, readonly) NSColor *divider;
@property(nonatomic, readonly) NSColor *text;
@property(nonatomic, readonly) NSColor *fill;
@property(nonatomic, readonly) NSColor *activeText;
@end

@interface TCDesign : NSObject
@property(nonatomic, readonly) NSInteger number;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) TCLook *look;
@end

@interface TCLanguage : NSObject
@property(nonatomic, readonly) NSInteger number;
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) BOOL ticked;
@property(nonatomic, readonly) BOOL hasSpellings;
@end

@interface TCApp : NSObject
@property(nonatomic, readonly) NSString *name;
@property(nonatomic, readonly) NSArray<NSString *> *identifiers;
// Where it is; nil if this Mac doesn't have it.
@property(nonatomic, readonly, nullable) NSString *path;
@property(nonatomic, readonly) BOOL excluded;
@end

@interface TCShortcut : NSObject
@property(nonatomic, readonly) NSString *typed;
@property(nonatomic, readonly) NSString *expansion;
@property(nonatomic, readonly) NSString *note; // "your own", "shipped, German"
@property(nonatomic, readonly) BOOL shipped;
@end

@interface TCSettings : NSObject

// Whether the texts are German (otherwise English).
@property(class, nonatomic, readonly) BOOL german;

// From the files again, after a change elsewhere.
- (void)reload;
// A new user's languages: the Mac's own and its keyboards'. Does nothing
// once there are settings.
- (void)startNewUser;

@property(nonatomic) BOOL enabled;
@property(nonatomic) BOOL bar;
@property(nonatomic) BOOL sentenceStarts;
@property(nonatomic) BOOL autoDetect;
@property(nonatomic) BOOL hinglish;
@property(nonatomic) BOOL writesShortcuts;
@property(nonatomic) BOOL compact;
@property(nonatomic) BOOL highlightMargin;
@property(nonatomic) NSInteger spelling;
@property(nonatomic) NSInteger language; // where detecting starts
@property(nonatomic) NSInteger backgroundOpacity;
@property(nonatomic) NSInteger wordsOpacity;
@property(class, nonatomic, readonly) NSInteger leastWordsOpacity;

// Those written first, the rest by name; the order stays until the next
// call, so no row jumps away under the mouse.
- (void)orderLanguages;
- (NSArray<TCLanguage *> *)languagesMatching:(NSString *)search;
- (NSArray<TCLanguage *> *)tickedLanguages;
// The last tick stays.
- (void)setLanguage:(NSInteger)number ticked:(BOOL)ticked NS_SWIFT_NAME(setLanguage(_:ticked:));

@property(nonatomic) NSInteger design;
@property(nonatomic, readonly) TCLook *look;
@property(nonatomic, readonly) NSArray<TCDesign *> *designs;
@property(nonatomic, readonly) TCProblem problem;
- (NSColor *)colorOf:(TCPart)part NS_SWIFT_NAME(color(of:));
// nil: the system's accent color for the highlight, for the frame one made
// from the background and the text. The other two always have one.
- (void)setColor:(nullable NSColor *)color of:(TCPart)part NS_SWIFT_NAME(setColor(_:of:));
- (void)makeReadable;

// Looks through this Mac's apps; the excluded ones go first.
- (void)findApps;
// The same beside the main thread: the first look at every app's name
// takes seconds on a Mac that has just started.
- (void)findAppsThen:(void (^)(void))done NS_SWIFT_NAME(findApps(then:));
- (NSArray<TCApp *> *)appsMatching:(NSString *)search;
- (void)setApp:(TCApp *)app excluded:(BOOL)excluded NS_SWIFT_NAME(setApp(_:excluded:));

@property(nonatomic, readonly) BOOL hasRemovedShortcuts;
- (NSArray<TCShortcut *> *)shortcutsMatching:(NSString *)search;
// What is wrong with it, or nil once it is saved.
- (nullable NSString *)addShortcut:(NSString *)typed expansion:(NSString *)expansion NS_SWIFT_NAME(addShortcut(_:expansion:));
- (void)removeShortcut:(TCShortcut *)shortcut NS_SWIFT_NAME(removeShortcut(_:));
- (void)restoreShippedShortcuts;

@property(nonatomic, readonly) NSInteger learnedCount;
- (NSArray<NSString *> *)learnedWordsMatching:(NSString *)search alphabetical:(BOOL)alphabetical;
- (void)forget:(NSString *)word;
- (void)forgetAll;

@property(nonatomic, readonly) NSURL *guideAddress;
@property(nonatomic, readonly) NSURL *coffeeAddress;
// Asking for it takes the star's line out of the input menu.
- (NSURL *)starAddress;

@end

NS_ASSUME_NONNULL_END
