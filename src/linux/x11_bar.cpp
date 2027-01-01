#include "x11_bar.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string_view>

#ifdef TC_HAVE_X11BAR

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/shape.h>
#include <cairo-xlib.h>
#include <cairo.h>
#include <glib.h>
#include <pango/pangocairo.h>

namespace
{
    void SetColor(cairo_t *cr, Bar::Color color, double alpha = 1)
    {
        cairo_set_source_rgba(cr, color.r / 255.0, color.g / 255.0, color.b / 255.0, alpha);
    }

    void RoundedRect(cairo_t *cr, double left, double top, double right, double bottom, double radius)
    {
        cairo_new_sub_path(cr);
        cairo_arc(cr, right - radius, top + radius, radius, -G_PI / 2, 0);
        cairo_arc(cr, right - radius, bottom - radius, radius, 0, G_PI / 2);
        cairo_arc(cr, left + radius, bottom - radius, radius, G_PI / 2, G_PI);
        cairo_arc(cr, left + radius, top + radius, radius, G_PI, 3 * G_PI / 2);
        cairo_close_path(cr);
    }

    // Xft.dpi from the X resources, as GTK and Qt read it; 96 without.
    int ScreenDpi(Display *display)
    {
        const char *resources = XResourceManagerString(display);
        if (resources == nullptr)
            return 96;
        XrmInitialize();
        XrmDatabase database = XrmGetStringDatabase(resources);
        int dpi = 96;
        char *type = nullptr;
        XrmValue value{};
        if (database != nullptr && XrmGetResource(database, "Xft.dpi", "Xft.Dpi", &type, &value) && value.addr != nullptr)
        {
            int read = static_cast<int>(std::strtod(value.addr, nullptr) + 0.5);
            if (read >= 48 && read <= 480)
                dpi = read;
        }
        if (database != nullptr)
            XrmDestroyDatabase(database);
        return dpi;
    }

    bool Contains(const Bar::Rect &rect, int x, int y)
    {
        return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
    }

    Bar::Rect Intersect(const Bar::Rect &a, const Bar::Rect &b)
    {
        Bar::Rect both{ std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom) };
        if (both.right <= both.left || both.bottom <= both.top)
            return a;
        return both;
    }
}

struct X11Bar::State
{
    Display *display = nullptr;
    int screen = 0;
    Window root = 0;
    Window window = 0;
    Visual *visual = nullptr;
    Colormap colormap = 0;
    Atom compositor = 0; // owned while something blends windows; 0 without an alpha channel
    GSource *source = nullptr;
    Atom testProperty = 0;
    Atom utf8 = 0;

    std::array<std::string, 3> slots;
    bool middleActive = false;
    bool mirrored = false;
    X11Bar::Style style{ { BarLook::kLight, BarLook::ActiveFrom(Bar::kActive) }, false, {} };
    Bar::Layout layout;
    Bar::Rect caret;
    int dpi = 96;
    int hovered = -1;
    bool mapped = false;
    int shapedWidth = 0;
    int shapedHeight = 0;
    std::function<void(int)> clicked;

    ~State()
    {
        if (source != nullptr)
        {
            g_source_destroy(source);
            g_source_unref(source);
        }
        if (display != nullptr)
        {
            if (window != 0)
                XDestroyWindow(display, window);
            if (colormap != 0)
                XFreeColormap(display, colormap);
            XCloseDisplay(display);
        }
    }

    PangoLayout *TextLayout(cairo_t *cr, const std::string &text) const
    {
        PangoLayout *pango = pango_cairo_create_layout(cr);
        PangoFontDescription *font = pango_font_description_from_string("Sans");
        pango_font_description_set_absolute_size(font, Bar::FontPixels(dpi, style.compact) * PANGO_SCALE);
        pango_layout_set_font_description(pango, font);
        pango_font_description_free(font);
        pango_layout_set_text(pango, text.c_str(), static_cast<int>(text.size()));
        return pango;
    }

    void LayOut()
    {
        cairo_surface_t *scratch = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
        cairo_t *cr = cairo_create(scratch);
        std::array<Bar::Size, 3> sizes{};
        for (size_t i = 0; i < slots.size(); ++i)
        {
            PangoLayout *pango = TextLayout(cr, slots[i]);
            pango_layout_get_pixel_size(pango, &sizes[i].width, &sizes[i].height);
            g_object_unref(pango);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(scratch);
        layout = Bar::LayOut(sizes, dpi, mirrored, style.compact);
    }

    // The monitor the caret is on, less the panels' room (_NET_WORKAREA).
    Bar::Rect WorkArea() const
    {
        Bar::Rect screenRect{ 0, 0, DisplayWidth(display, screen), DisplayHeight(display, screen) };
        Bar::Rect monitorRect = screenRect;
        int count = 0;
        XRRMonitorInfo *monitors = XRRGetMonitors(display, root, True, &count);
        int caretX = (caret.left + caret.right) / 2;
        int caretY = (caret.top + caret.bottom) / 2;
        for (int i = 0; i < count; ++i)
        {
            Bar::Rect rect{ monitors[i].x, monitors[i].y, monitors[i].x + monitors[i].width, monitors[i].y + monitors[i].height };
            if (Contains(rect, caretX, caretY) || (i == 0 && count > 0))
                monitorRect = rect;
            if (Contains(rect, caretX, caretY))
                break;
        }
        if (monitors != nullptr)
            XRRFreeMonitors(monitors);

        Atom workArea = XInternAtom(display, "_NET_WORKAREA", True);
        if (workArea == 0)
            return monitorRect;
        Atom type = 0;
        int format = 0;
        unsigned long items = 0, left = 0;
        unsigned char *data = nullptr;
        Bar::Rect result = monitorRect;
        if (XGetWindowProperty(display, root, workArea, 0, 4, False, XA_CARDINAL, &type, &format, &items, &left, &data) == Success
            && data != nullptr && format == 32 && items >= 4)
        {
            const long *area = reinterpret_cast<const long *>(data);
            Bar::Rect desktop{ static_cast<int>(area[0]), static_cast<int>(area[1]),
                static_cast<int>(area[0] + area[2]), static_cast<int>(area[1] + area[3]) };
            result = Intersect(monitorRect, desktop);
        }
        if (data != nullptr)
            XFree(data);
        return result;
    }

    // Rounded as the Windows bar's window region.
    void Shape(int width, int height)
    {
        if (width == shapedWidth && height == shapedHeight)
            return;
        Pixmap mask = XCreatePixmap(display, window, width, height, 1);
        cairo_surface_t *surface = cairo_xlib_surface_create_for_bitmap(display, mask, ScreenOfDisplay(display, screen), width, height);
        cairo_t *cr = cairo_create(surface);
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
        cairo_set_source_rgba(cr, 0, 0, 0, 1);
        RoundedRect(cr, 0, 0, width, height, Bar::Scale(Bar::kCornerRadius, dpi));
        cairo_fill(cr);
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        XShapeCombineMask(display, window, ShapeBounding, 0, 0, mask, ShapeSet);
        XFreePixmap(display, mask);
        shapedWidth = width;
        shapedHeight = height;
    }

    void Draw()
    {
        if (!mapped)
            return;
        int width = layout.size.width;
        int height = layout.size.height;
        cairo_surface_t *surface = cairo_xlib_surface_create(display, window, visual, width, height);
        cairo_t *cr = cairo_create(surface);
        cairo_push_group(cr);

        const BarLook::Palette &palette = style.look.palette;
        // What is behind the window is seen only where something composes them;
        // the words fade into the background everywhere.
        const bool blended = style.opacity.background < 100 && compositor != 0 && XGetSelectionOwner(display, compositor) != 0;
        const double alpha = blended ? style.opacity.background / 100.0 : 1;
        // In place of what is there, or two see-through colors would add up.
        auto line = [&](auto draw) {
            cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            cairo_set_line_width(cr, 1);
            draw();
            cairo_stroke(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        };
        SetColor(cr, palette.background, alpha);
        cairo_paint(cr);
        SetColor(cr, palette.divider, alpha);
        for (int divider : layout.dividers)
        {
            line([&] {
                cairo_move_to(cr, divider + 0.5, 0);
                cairo_line_to(cr, divider + 0.5, height);
            });
        }
        SetColor(cr, palette.border, alpha);
        line([&] { RoundedRect(cr, 0.5, 0.5, width - 0.5, height - 0.5, Bar::Scale(Bar::kCornerRadius, dpi)); });
        const int active = middleActive ? 1 : -1;
        const int pointed = hovered != active ? hovered : -1;
        auto mark = [&](int index, Bar::Color color, double seen) {
            if (index < 0)
                return;
            const Bar::Mark place = Bar::Highlight(layout, index, dpi, style.highlightMargin);
            SetColor(cr, color, seen);
            RoundedRect(cr, place.rect.left, place.rect.top, place.rect.right, place.rect.bottom, place.radius);
            cairo_fill(cr);
        };
        // No border or line shows through a see-through highlight.
        if (!style.highlightMargin)
        {
            cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            mark(pointed, palette.background, alpha);
            mark(active, palette.background, alpha);
            cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        }
        cairo_push_group(cr);
        mark(pointed, palette.hover, 1);
        mark(active, style.look.active.fill, 1);
        for (int i = 0; i < 3; ++i)
        {
            const Bar::Rect &segment = layout.segments[i];
            PangoLayout *pango = TextLayout(cr, slots[i]);
            int textWidth = 0, textHeight = 0;
            pango_layout_get_pixel_size(pango, &textWidth, &textHeight);
            SetColor(cr, i == active ? style.look.active.text : palette.text);
            cairo_move_to(cr, segment.left + (segment.right - segment.left - textWidth) / 2,
                segment.top + (segment.bottom - segment.top - textHeight) / 2);
            pango_cairo_show_layout(cr, pango);
            g_object_unref(pango);
        }
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, style.opacity.words / 100.0);

        cairo_pop_group_to_source(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_paint(cr);
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        PublishForTests();
        XFlush(display);
    }

    // What the bar shows, for the typing tests (TAPCORRECT_BAR_PROPERTY=1):
    // a window property they read back, as the Windows bar answers its
    // segment query. Read-only, off otherwise.
    void PublishForTests()
    {
        if (testProperty == 0)
            return;
        std::string text = "slots=" + slots[0] + "\t" + slots[1] + "\t" + slots[2] + "\nactive=" + (middleActive ? "1" : "0")
            + "\nhover=" + std::to_string(hovered) + "\nsegments=";
        for (int i = 0; i < 3; ++i)
            text += std::to_string(layout.segments[i].left) + " " + std::to_string(layout.segments[i].right) + (i < 2 ? "," : "");
        auto color = [](Bar::Color c) { return std::to_string(c.r) + " " + std::to_string(c.g) + " " + std::to_string(c.b); };
        text += "\ncolors=" + color(style.look.active.fill) + "," + color(style.look.active.text);
        text += "\npalette=" + color(style.look.palette.background) + "," + color(style.look.palette.text);
        text += "\ncaret=" + std::to_string(caret.left) + " " + std::to_string(caret.top) + " " + std::to_string(caret.right) + " "
            + std::to_string(caret.bottom) + "\n";
        XChangeProperty(display, window, testProperty, utf8, 8, PropModeReplace,
            reinterpret_cast<const unsigned char *>(text.data()), static_cast<int>(text.size()));
    }

    void Place()
    {
        Bar::Point at = Bar::Place(caret, layout.size, WorkArea(), dpi, style.compact);
        XMoveResizeWindow(display, window, at.x, at.y, layout.size.width, layout.size.height);
        Shape(layout.size.width, layout.size.height);
    }

    void SetHovered(int index)
    {
        if (index == hovered)
            return;
        hovered = index;
        Draw();
    }

    void Handle(const XEvent &event)
    {
        switch (event.type)
        {
        case Expose:
            if (event.xexpose.count == 0)
                Draw();
            break;
        case MotionNotify:
            SetHovered(Bar::HitTest(layout, event.xmotion.x, event.xmotion.y));
            break;
        case LeaveNotify:
            SetHovered(-1);
            break;
        case ButtonPress:
            if (event.xbutton.button == Button1)
            {
                int index = Bar::HitTest(layout, event.xbutton.x, event.xbutton.y);
                if (index >= 0 && clicked)
                    clicked(index);
            }
            break;
        default:
            break;
        }
    }

    void DispatchPending()
    {
        while (XPending(display) > 0)
        {
            XEvent event;
            XNextEvent(display, &event);
            Handle(event);
        }
    }
};

namespace
{
    // The X connection on the GLib main loop. Xlib may read events into its
    // own queue during any request, so a plain fd watch could miss them:
    // prepare and check ask Xlib's queue too (as GDK does).
    struct XSource
    {
        GSource source;
        GPollFD poll;
        X11Bar::State *state;
    };

    gboolean XPrepare(GSource *source, gint *timeout)
    {
        *timeout = -1;
        return XPending(reinterpret_cast<XSource *>(source)->state->display) > 0;
    }
    gboolean XCheck(GSource *source)
    {
        XSource *x = reinterpret_cast<XSource *>(source);
        return (x->poll.revents & G_IO_IN) != 0 || XPending(x->state->display) > 0;
    }
    gboolean XDispatch(GSource *source, GSourceFunc, gpointer)
    {
        reinterpret_cast<XSource *>(source)->state->DispatchPending();
        return G_SOURCE_CONTINUE;
    }
    GSourceFuncs xSourceFuncs = { XPrepare, XCheck, XDispatch, nullptr, nullptr, nullptr };

    bool HasWord(std::string_view text, std::string_view word)
    {
        // XDG_CURRENT_DESKTOP is a colon-separated list ("ubuntu:GNOME").
        size_t start = 0;
        while (start <= text.size())
        {
            size_t end = text.find(':', start);
            if (end == std::string_view::npos)
                end = text.size();
            if (text.substr(start, end - start) == word)
                return true;
            start = end + 1;
        }
        return false;
    }
}

bool X11Bar::WantedHere()
{
    const char *forced = std::getenv("TAPCORRECT_BAR");
    if (forced != nullptr && std::strcmp(forced, "window") == 0)
        return std::getenv("DISPLAY") != nullptr;
    if (forced != nullptr && std::strcmp(forced, "panel") == 0)
        return false;
    const char *desktop = std::getenv("XDG_CURRENT_DESKTOP");
    if (desktop != nullptr && HasWord(desktop, "GNOME"))
        return false;
    const char *session = std::getenv("XDG_SESSION_TYPE");
    if (std::getenv("WAYLAND_DISPLAY") != nullptr || (session != nullptr && std::strcmp(session, "wayland") == 0))
        return false;
    return std::getenv("DISPLAY") != nullptr;
}

std::unique_ptr<X11Bar> X11Bar::OpenIfWanted()
{
    if (!WantedHere())
        return nullptr;
    auto state = std::make_unique<State>();
    state->display = XOpenDisplay(nullptr);
    if (state->display == nullptr)
        return nullptr;
    int shapeEvent = 0, shapeError = 0;
    if (!XShapeQueryExtension(state->display, &shapeEvent, &shapeError))
        return nullptr;
    state->screen = DefaultScreen(state->display);
    state->root = RootWindow(state->display, state->screen);
    state->visual = DefaultVisual(state->display, state->screen);
    state->dpi = ScreenDpi(state->display);

    XSetWindowAttributes attributes{};
    attributes.override_redirect = True;
    attributes.save_under = True;
    // With an alpha channel where the server has one.
    int depth = DefaultDepth(state->display, state->screen);
    XVisualInfo found{};
    if (XMatchVisualInfo(state->display, state->screen, 32, TrueColor, &found))
    {
        state->visual = found.visual;
        depth = 32;
        const std::string selection = "_NET_WM_CM_S" + std::to_string(state->screen);
        state->compositor = XInternAtom(state->display, selection.c_str(), False);
    }
    state->colormap = XCreateColormap(state->display, state->root, state->visual, AllocNone);
    attributes.colormap = state->colormap;
    attributes.border_pixel = 0;
    // Nothing painted before the bar itself is.
    attributes.background_pixmap = None;
    attributes.event_mask = ExposureMask | PointerMotionMask | LeaveWindowMask | ButtonPressMask;
    state->window = XCreateWindow(state->display, state->root, 0, 0, 1, 1, 0, depth, InputOutput, state->visual,
        CWOverrideRedirect | CWSaveUnder | CWBackPixmap | CWBorderPixel | CWColormap | CWEventMask, &attributes);

    // Never the keyboard focus; named for window lists and compositors.
    XWMHints hints{};
    hints.flags = InputHint;
    hints.input = False;
    XSetWMHints(state->display, state->window, &hints);
    XClassHint classHint{ const_cast<char *>("tapcorrect-bar"), const_cast<char *>("TapCorrect") };
    XSetClassHint(state->display, state->window, &classHint);
    XStoreName(state->display, state->window, "TapCorrect");
    Atom windowType = XInternAtom(state->display, "_NET_WM_WINDOW_TYPE", False);
    Atom combo = XInternAtom(state->display, "_NET_WM_WINDOW_TYPE_COMBO", False);
    XChangeProperty(state->display, state->window, windowType, XA_ATOM, 32, PropModeReplace,
        reinterpret_cast<const unsigned char *>(&combo), 1);

    state->utf8 = XInternAtom(state->display, "UTF8_STRING", False);
    const char *property = std::getenv("TAPCORRECT_BAR_PROPERTY");
    if (property != nullptr && std::strcmp(property, "1") == 0)
        state->testProperty = XInternAtom(state->display, "_TAPCORRECT_BAR", False);

    XSource *source = reinterpret_cast<XSource *>(g_source_new(&xSourceFuncs, sizeof(XSource)));
    source->state = state.get();
    source->poll.fd = ConnectionNumber(state->display);
    source->poll.events = G_IO_IN;
    g_source_add_poll(&source->source, &source->poll);
    g_source_attach(&source->source, nullptr);
    state->source = &source->source;
    XFlush(state->display);
    return std::unique_ptr<X11Bar>(new X11Bar(std::move(state)));
}

X11Bar::X11Bar(std::unique_ptr<State> state) : _state(std::move(state)) {}
X11Bar::~X11Bar() = default;

void X11Bar::SetClickHandler(std::function<void(int)> handler)
{
    _state->clicked = std::move(handler);
}

void X11Bar::Show(const std::array<std::string, 3> &slots, bool middleActive, const Style &style,
    const Bar::Rect &caret, bool mirrored)
{
    State &s = *_state;
    s.slots = slots;
    s.mirrored = mirrored;
    s.middleActive = middleActive;
    s.style = style;
    s.caret = caret;
    s.LayOut();
    s.Place();
    if (!s.mapped)
    {
        XMapRaised(s.display, s.window);
        s.mapped = true;
    }
    else
    {
        XRaiseWindow(s.display, s.window);
    }
    s.Draw();
}

void X11Bar::MoveTo(const Bar::Rect &caret)
{
    State &s = *_state;
    if (!s.mapped)
        return;
    s.caret = caret;
    s.Place();
    s.PublishForTests();
    XFlush(s.display);
}

void X11Bar::Hide()
{
    State &s = *_state;
    if (!s.mapped)
        return;
    XUnmapWindow(s.display, s.window);
    s.mapped = false;
    s.hovered = -1;
    XFlush(s.display);
}

bool X11Bar::Visible() const
{
    return _state->mapped;
}

#else

// Built without the X11 and cairo development files: the panel draws.
struct X11Bar::State
{
};
bool X11Bar::WantedHere() { return false; }
std::unique_ptr<X11Bar> X11Bar::OpenIfWanted() { return nullptr; }
X11Bar::X11Bar(std::unique_ptr<State> state) : _state(std::move(state)) {}
X11Bar::~X11Bar() = default;
void X11Bar::SetClickHandler(std::function<void(int)>) {}
void X11Bar::Show(const std::array<std::string, 3> &, bool, const HighlightPalette::Colors &, const Bar::Rect &) {}
void X11Bar::MoveTo(const Bar::Rect &) {}
void X11Bar::Hide() {}
bool X11Bar::Visible() const { return false; }

#endif
