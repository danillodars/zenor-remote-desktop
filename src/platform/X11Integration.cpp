#include "platform/X11Integration.h"

#ifdef ZENOR_HAVE_X11

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>

namespace zenor::platform {

X11KeyboardGrab::~X11KeyboardGrab() {
    ungrab();
}

bool X11KeyboardGrab::grab(void* display, std::uint64_t window) {
    if (display == nullptr || window == 0)
        return false;
    auto* dpy = static_cast<Display*>(display);
    const int rc =
        XGrabKeyboard(dpy, static_cast<Window>(window), True, GrabModeAsync, GrabModeAsync, CurrentTime);
    if (rc != GrabSuccess)
        return false;
    XFlush(dpy);
    display_ = display;
    active_ = true;
    return true;
}

void X11KeyboardGrab::ungrab() {
    if (!active_ || display_ == nullptr)
        return;
    auto* dpy = static_cast<Display*>(display_);
    XUngrabKeyboard(dpy, CurrentTime);
    XFlush(dpy);
    active_ = false;
}

bool x11SetFullscreenMonitors(void* display, std::uint64_t window, std::uint32_t top, std::uint32_t bottom,
                              std::uint32_t left, std::uint32_t right) {
    if (display == nullptr || window == 0)
        return false;
    auto* dpy = static_cast<Display*>(display);
    const Atom atom = XInternAtom(dpy, "_NET_WM_FULLSCREEN_MONITORS", False);
    if (atom == None)
        return false;

    XEvent ev = {};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = static_cast<Window>(window);
    ev.xclient.message_type = atom;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = static_cast<long>(top);
    ev.xclient.data.l[1] = static_cast<long>(bottom);
    ev.xclient.data.l[2] = static_cast<long>(left);
    ev.xclient.data.l[3] = static_cast<long>(right);
    ev.xclient.data.l[4] = 1; // origem: aplicação normal

    const Status ok = XSendEvent(dpy, DefaultRootWindow(dpy), False,
                                 SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(dpy);
    return ok != 0;
}

bool x11SkipTaskbar(void* display, std::uint64_t window) {
    if (display == nullptr || window == 0)
        return false;
    auto* dpy = static_cast<Display*>(display);
    XEvent ev = {};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = static_cast<Window>(window);
    ev.xclient.message_type = XInternAtom(dpy, "_NET_WM_STATE", False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 1; // _NET_WM_STATE_ADD
    ev.xclient.data.l[1] = static_cast<long>(XInternAtom(dpy, "_NET_WM_STATE_SKIP_TASKBAR", False));
    ev.xclient.data.l[2] = static_cast<long>(XInternAtom(dpy, "_NET_WM_STATE_SKIP_PAGER", False));
    ev.xclient.data.l[3] = 1; // origem: aplicação normal

    const Status ok = XSendEvent(dpy, DefaultRootWindow(dpy), False,
                                 SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(dpy);
    return ok != 0;
}

std::optional<std::uint16_t> x11LockStates(void* display) {
    if (display == nullptr)
        return std::nullopt;
    auto* dpy = static_cast<Display*>(display);
    std::uint16_t states = 0;
    const auto indicator = [&](const char* name, std::uint16_t bit) {
        Bool on = False;
        const Atom atom = XInternAtom(dpy, name, True);
        if (atom != None && XkbGetNamedIndicator(dpy, atom, nullptr, &on, nullptr, nullptr) && on)
            states |= bit;
    };
    indicator("Scroll Lock", 0x01);
    indicator("Num Lock", 0x02);
    indicator("Caps Lock", 0x04);
    return states;
}

std::optional<std::string> x11XkbRulesNames(void* display, unsigned& activeGroup) {
    if (display == nullptr)
        return std::nullopt;
    auto* dpy = static_cast<Display*>(display);
    activeGroup = 0;
    XkbStateRec state = {};
    if (XkbGetState(dpy, XkbUseCoreKbd, &state) == Success)
        activeGroup = state.group;

    const Atom atom = XInternAtom(dpy, "_XKB_RULES_NAMES", True);
    if (atom == None)
        return std::nullopt;
    Atom type = None;
    int format = 0;
    unsigned long items = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), atom, 0, 1024, False, XA_STRING, &type, &format,
                           &items, &remaining, &data) != Success ||
        data == nullptr) {
        return std::nullopt;
    }
    std::string raw(reinterpret_cast<const char*>(data), items);
    XFree(data);
    return raw;
}

} // namespace zenor::platform

#else // sem X11: stubs honestos (Wayland puro ou build headless)

namespace zenor::platform {

X11KeyboardGrab::~X11KeyboardGrab() = default;
bool X11KeyboardGrab::grab(void*, std::uint64_t) {
    return false;
}
void X11KeyboardGrab::ungrab() {
    active_ = false;
}

bool x11SetFullscreenMonitors(void*, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t,
                              std::uint32_t) {
    return false;
}

bool x11SkipTaskbar(void*, std::uint64_t) {
    return false;
}

std::optional<std::uint16_t> x11LockStates(void*) {
    return std::nullopt;
}

std::optional<std::string> x11XkbRulesNames(void*, unsigned& activeGroup) {
    activeGroup = 0;
    return std::nullopt;
}

} // namespace zenor::platform

#endif
