#include "focused_app.h"

#include <cstdlib>
#include <cstring>

#include <gio/gio.h>

#ifdef TC_HAVE_X11BAR
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif

namespace
{
    constexpr const char *kName = "com.tapcorrect.Engine";
    constexpr const char *kPath = "/com/tapcorrect/Engine";
    constexpr const char *kInterface =
        "<node><interface name='com.tapcorrect.Engine'>"
        "<method name='AppFocused'><arg type='as' direction='in' name='names'/></method>"
        "</interface></node>";

    // An X11 session, not Wayland's X server for older apps.
    bool X11Session()
    {
        const char *session = std::getenv("XDG_SESSION_TYPE");
        return std::getenv("DISPLAY") != nullptr && std::getenv("WAYLAND_DISPLAY") == nullptr &&
               (session == nullptr || std::strcmp(session, "wayland") != 0);
    }
}

struct FocusedApp::State
{
    std::vector<std::string> ids;
    unsigned version = 0;
    // The shell has spoken: it knows better than the X server.
    bool told = false;
    guint owner = 0;
    GDBusNodeInfo *node = nullptr;
#ifdef TC_HAVE_X11BAR
    Display *display = nullptr;
#endif

    void Set(std::vector<std::string> now)
    {
        if (now == ids)
            return;
        ids = std::move(now);
        ++version;
    }
};

namespace
{
    void OnCall(GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *, GVariant *parameters,
        GDBusMethodInvocation *invocation, gpointer data)
    {
        FocusedApp::State *state = static_cast<FocusedApp::State *>(data);
        std::vector<std::string> ids;
        GVariantIter *names = nullptr;
        g_variant_get(parameters, "(as)", &names);
        const gchar *name = nullptr;
        while (g_variant_iter_next(names, "&s", &name))
            if (*name != '\0')
                ids.push_back(name);
        g_variant_iter_free(names);
        state->told = true;
        state->Set(std::move(ids));
        g_dbus_method_invocation_return_value(invocation, nullptr);
    }

    void OnBus(GDBusConnection *connection, const gchar *, gpointer data)
    {
        static const GDBusInterfaceVTable calls = { OnCall, nullptr, nullptr, {} };
        FocusedApp::State *state = static_cast<FocusedApp::State *>(data);
        g_dbus_connection_register_object(connection, kPath, state->node->interfaces[0], &calls, state, nullptr, nullptr);
    }

#ifdef TC_HAVE_X11BAR
    int IgnoreError(Display *, XErrorEvent *) { return 0; }

    // The window class of the window with the keyboard. The focus may be
    // on a child without one: its nearest ancestor with one counts.
    std::vector<std::string> WindowClass(Display *display)
    {
        std::vector<std::string> ids;
        // The window may go away while it is asked.
        XErrorHandler before = XSetErrorHandler(IgnoreError);
        Window window = None;
        int revert = 0;
        XGetInputFocus(display, &window, &revert);
        for (int depth = 0; depth < 32 && window != None && window != PointerRoot && ids.empty(); ++depth)
        {
            XClassHint hint{};
            if (XGetClassHint(display, window, &hint))
            {
                for (char *name : { hint.res_class, hint.res_name })
                {
                    if (name != nullptr && *name != '\0')
                        ids.push_back(name);
                    if (name != nullptr)
                        XFree(name);
                }
            }
            Window root = None;
            Window parent = None;
            Window *children = nullptr;
            unsigned count = 0;
            if (!XQueryTree(display, window, &root, &parent, &children, &count))
                break;
            if (children != nullptr)
                XFree(children);
            window = parent == root ? None : parent;
        }
        XSync(display, False);
        XSetErrorHandler(before);
        return ids;
    }
#endif
}

FocusedApp::FocusedApp() : _state(std::make_unique<State>())
{
    _state->node = g_dbus_node_info_new_for_xml(kInterface, nullptr);
    _state->owner = g_bus_own_name(G_BUS_TYPE_SESSION, kName, G_BUS_NAME_OWNER_FLAGS_NONE, OnBus, nullptr, nullptr, _state.get(), nullptr);
#ifdef TC_HAVE_X11BAR
    if (X11Session())
        _state->display = XOpenDisplay(nullptr);
#endif
}

FocusedApp::~FocusedApp()
{
    g_bus_unown_name(_state->owner);
    g_dbus_node_info_unref(_state->node);
#ifdef TC_HAVE_X11BAR
    if (_state->display != nullptr)
        XCloseDisplay(_state->display);
#endif
}

void FocusedApp::FieldFocused()
{
#ifdef TC_HAVE_X11BAR
    if (!_state->told && _state->display != nullptr)
        _state->Set(WindowClass(_state->display));
#endif
}

const std::vector<std::string> &FocusedApp::Ids() const { return _state->ids; }
unsigned FocusedApp::Version() const { return _state->version; }
