#include "bar_window.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    // The bar's sizes are given at 96 DPI; a point on the Mac is that size.
    constexpr int kDpi = 96;

    NSString *ToNSString(const std::wstring &text)
    {
        // The engine's strings hold UTF-16 units, one per wchar_t.
        std::u16string units(text.begin(), text.end());
        return [NSString stringWithCharacters:reinterpret_cast<const unichar *>(units.data()) length:units.size()];
    }
    NSColor *ToNSColor(Bar::Color c, int percent)
    {
        return [NSColor colorWithSRGBRed:c.r / 255.0 green:c.g / 255.0 blue:c.b / 255.0 alpha:percent / 100.0];
    }
    NSRect ToNSRect(const Bar::Rect &r) { return NSMakeRect(r.left, r.top, r.right - r.left, r.bottom - r.top); }
}

@interface TapCorrectBarView : NSView
{
@public
    Bar::Layout _layout;
    BarLook::Look _look;
    BarLook::Opacity _opacity;
    bool _highlightMargin;
    std::function<void(int)> _clicked;
}
@property(nonatomic, copy) NSArray<NSString *> *words;
@property(nonatomic) BOOL middleActive;
@property(nonatomic, strong) NSFont *font;
@end

@implementation TapCorrectBarView

- (BOOL)isFlipped { return YES; }
- (BOOL)isAccessibilityElement { return NO; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

- (void)drawRect:(NSRect)dirty
{
    const NSRect outline = NSInsetRect(self.bounds, 0.5, 0.5);
    NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:outline xRadius:Bar::kCornerRadius yRadius:Bar::kCornerRadius];
    [ToNSColor(_look.palette.background, _opacity.background) setFill];
    [shape fill];
    [ToNSColor(_look.palette.border, _opacity.background) setStroke];
    [shape stroke];
    [ToNSColor(_look.palette.divider, _opacity.background) setFill];
    for (int x : _layout.dividers)
        NSRectFillUsingOperation(NSMakeRect(x, 1, 1, std::max(0.0, self.bounds.size.height - 2)), NSCompositingOperationSourceOver);
    for (NSUInteger i = 0; i < self.words.count && i < _layout.segments.size(); ++i)
    {
        const bool active = i == 1 && self.middleActive;
        if (active)
        {
            const Bar::Mark mark = Bar::Highlight(_layout, static_cast<int>(i), kDpi, _highlightMargin);
            [ToNSColor(_look.active.fill, _opacity.words) setFill];
            [[NSBezierPath bezierPathWithRoundedRect:ToNSRect(mark.rect) xRadius:mark.radius yRadius:mark.radius] fill];
        }
        NSDictionary *style = @{ NSFontAttributeName : self.font,
            NSForegroundColorAttributeName : ToNSColor(active ? _look.active.text : _look.palette.text, _opacity.words) };
        const NSSize size = [self.words[i] sizeWithAttributes:style];
        const NSRect box = ToNSRect(_layout.segments[i]);
        [self.words[i] drawAtPoint:NSMakePoint(NSMidX(box) - size.width / 2, NSMidY(box) - size.height / 2) withAttributes:style];
    }
}

- (void)mouseDown:(NSEvent *)event
{
    const NSPoint at = [self convertPoint:event.locationInWindow fromView:nil];
    const int index = Bar::HitTest(_layout, static_cast<int>(at.x), static_cast<int>(at.y));
    if (index >= 0 && static_cast<NSUInteger>(index) < self.words.count && self.words[index].length > 0 && _clicked)
        _clicked(index);
}

@end

// Only to look at. VoiceOver took it for a system dialog: it left the text at
// every word, said that the dialog is empty, and read the whole text again.
// The corrected word is read out by VoiceOver itself, as the text changes.
@interface TapCorrectBarPanel : NSPanel
@end

@implementation TapCorrectBarPanel
- (BOOL)isAccessibilityElement { return NO; }
- (BOOL)isAccessibilityHidden { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityUnknownRole; }
- (NSAccessibilitySubrole)accessibilitySubrole { return NSAccessibilityUnknownSubrole; }
- (NSArray *)accessibilityChildren { return @[]; }
@end

BarWindow::BarWindow(std::function<void(int)> clicked)
{
    _panel = [[TapCorrectBarPanel alloc] initWithContentRect:NSMakeRect(0, 0, 100, 30)
                                        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                          backing:NSBackingStoreBuffered
                                            defer:YES];
    _panel.level = NSPopUpMenuWindowLevel;
    _panel.opaque = NO;
    _panel.backgroundColor = NSColor.clearColor;
    _panel.hasShadow = YES;
    _panel.releasedWhenClosed = NO;
    // Over full screen apps too, and on whichever desktop the user is.
    _panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    TapCorrectBarView *view = [[TapCorrectBarView alloc] initWithFrame:NSMakeRect(0, 0, 100, 30)];
    view->_clicked = std::move(clicked);
    _panel.contentView = view;
}

void BarWindow::Show(const TypingSession::Bar &bar, const BarLook::Look &look, BarLook::Opacity opacity, bool compact, bool highlightMargin, NSRect caret)
{
    TapCorrectBarView *view = static_cast<TapCorrectBarView *>(_panel.contentView);
    view.font = [NSFont systemFontOfSize:Bar::FontPixels(kDpi, compact)];
    view.words = @[ ToNSString(L"\"" + bar.word + L"\""), ToNSString(bar.middle), ToNSString(bar.right) ];
    view.middleActive = bar.middleActive;
    view->_look = look;
    view->_opacity = opacity;
    view->_highlightMargin = highlightMargin;
    // The system draws a shadow after what is opaque: letters on nothing
    // would get one each.
    _panel.hasShadow = !opacity.SeeThrough();
    std::array<Bar::Size, 3> sizes;
    for (NSUInteger i = 0; i < 3; ++i)
    {
        const NSSize size = [view.words[i] sizeWithAttributes:@{ NSFontAttributeName : view.font }];
        sizes[i] = { static_cast<int>(std::ceil(size.width)), static_cast<int>(std::ceil(size.height)) };
    }
    view->_layout = Bar::LayOut(sizes, kDpi, bar.RightToLeft(), compact);

    // src/ui counts from the top, the Mac from the bottom of the first screen.
    NSScreen *screen = NSScreen.screens.firstObject;
    const CGFloat top = NSMaxY(screen.frame);
    for (NSScreen *candidate in NSScreen.screens)
        if (NSPointInRect(caret.origin, candidate.frame))
            screen = candidate;
    auto turned = [top](NSRect r)
    {
        return Bar::Rect{ static_cast<int>(NSMinX(r)), static_cast<int>(top - NSMaxY(r)), static_cast<int>(NSMaxX(r)),
            static_cast<int>(top - NSMinY(r)) };
    };
    const Bar::Size size = view->_layout.size;
    const Bar::Point at = Bar::Place(turned(caret), size, turned(screen.visibleFrame), kDpi, compact);
    [_panel setFrame:NSMakeRect(at.x, top - at.y - size.height, size.width, size.height) display:NO];
    view.needsDisplay = YES;
    [_panel orderFrontRegardless];
    [_panel invalidateShadow];
}

void BarWindow::Hide()
{
    [_panel orderOut:nil];
}
