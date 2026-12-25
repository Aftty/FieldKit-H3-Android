// The virtual gamepad, keys and mouse buttons through the runtime's own GameController and AppKit code, as a game sees them:
// connect and disconnect, buttons held together, analog values, and that nothing stays held when the app goes to the
// background. No game and no phone: an observer class made here stands in for the game. Built by run_pad_input_test.py.

#include <unistd.h>

#include <cstdio>
#include <string>

#include "core/logger.hpp"
#include "core/startup_trace.hpp"
#include "darwin/darwin_crt.hpp"
#include "frameworks/frameworks_core.hpp"
#include "frameworks/pad_presence.hpp"
#include "loader/dyld_compat.hpp"
#include "loader/symbol_resolver.hpp"
#include "objc/objc_runtime.hpp"

using namespace machlator;
namespace fw = machlator::frameworks;

// frameworks_ext.cpp is not linked here. Left out, the call gave back its own argument: a C string where a CFString belongs,
// harmless only while the linker put that string at an address that is no multiple of 8.
void* machlator::frameworks::framework_string_constant(const char* name) { return cf_make_string(name); }

static int g_failed = 0, g_checks = 0;
#define CHECK(c) \
    do { \
        ++g_checks; \
        if (!(c)) { \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
            ++g_failed; \
        } \
    } while (0)

template <class R = void*, class... A>
static R send(void* obj, const char* sel, A... args) {
    return reinterpret_cast<R (*)(void*, objc::SEL, A...)>(&objc::mlr_objc_msgSend)(obj, objc::register_selector(sel), args...);
}

static int g_connected = 0, g_disconnected = 0;
static void* g_object = nullptr;

static void observe(void* observer, const char* sel, const char* name) {
    send(send(objc::lookup_class("NSNotificationCenter"), "defaultCenter"), "addObserver:selector:name:object:", observer,
         objc::register_selector(sel), send(objc::lookup_class("NSString"), "stringWithUTF8String:", name), static_cast<void*>(nullptr));
}
static uint64_t controllers() { return send<uint64_t>(send(objc::lookup_class("GCController"), "controllers"), "count"); }
static float value(void* pad, const char* element) { return send<float>(send(pad, element), "value"); }
static bool pressed(void* pad, const char* element) { return send<bool>(send(pad, element), "isPressed"); }
static float axis(void* pad, const char* stick, const char* which) { return send<float>(send(send(pad, stick), which), "value"); }

int main(int, char** argv) {
    loader::SymbolResolver resolver;
    loader::DyldRuntime dyld(resolver);
    darwin::register_darwin_symbols(resolver, &dyld, argv[0]);
    objc::register_objc_runtime(resolver);
    fw::register_framework_shims(resolver);
    trace::enable("MLR_HITMAN");

    objc::ObjcClass* const cls = objc::register_class("PadObserver", objc::lookup_class("NSObject"));
    objc::register_method(cls, "padCame:", reinterpret_cast<objc::IMP>(+[](void*, objc::SEL, void* n) {
        ++g_connected;
        g_object = send(n, "object");
    }));
    objc::register_method(cls, "padWent:", reinterpret_cast<objc::IMP>(+[](void*, objc::SEL, void*) { ++g_disconnected; }));
    void* const observer = send(send(cls, "alloc"), "init");
    observe(observer, "padCame:", "GCControllerDidConnectNotification");
    observe(observer, "padWent:", "GCControllerDidDisconnectNotification");

    // As it always was: a pad that is there for good, whatever the launcher says.
    CHECK(!fw::pad_can_disconnect() && controllers() == 1);
    fw::set_gamepad_present(true);
    fw::main_run_loop_tick();
    fw::set_gamepad_present(false);
    fw::main_run_loop_tick();
    CHECK(controllers() == 1 && g_disconnected == 0);

    fw::allow_pad_disconnect(true);
    fw::main_run_loop_tick();
    CHECK(controllers() == 1 && g_disconnected == 0);  // no pad named since: none is taken away
    fw::set_gamepad_present(true);
    fw::main_run_loop_tick();
    CHECK(controllers() == 1 && g_connected == 0);

    // The first press announces the pad, once, and everything pressed together arrives together.
    fw::VirtualGamepadState st;
    st.buttons = 1u << fw::kVgpA | 1u << fw::kVgpX | 1u << fw::kVgpLeftShoulder | 1u << fw::kVgpRightThumbstickButton |
                 1u << fw::kVgpDpadLeft | 1u << fw::kVgpMenu;
    st.lx = -0.5f, st.ly = 1.0f, st.rx = 0.25f, st.ry = -1.0f, st.lt = 0.1f, st.rt = 0.75f;
    fw::set_virtual_gamepad_state(st);
    fw::main_run_loop_tick();
    CHECK(g_connected == 1);
    void* const pad = send(g_object, "extendedGamepad");
    CHECK(g_object != nullptr && pad != nullptr);
    if (!pad) return 1;
    CHECK(pressed(pad, "buttonA") && pressed(pad, "buttonX") && !pressed(pad, "buttonB") && !pressed(pad, "buttonY"));
    CHECK(pressed(pad, "leftShoulder") && !pressed(pad, "rightShoulder") && pressed(pad, "buttonMenu"));
    CHECK(pressed(pad, "rightThumbstickButton") && !pressed(pad, "leftThumbstickButton"));
    CHECK(value(pad, "leftTrigger") == 0.1f && value(pad, "rightTrigger") == 0.75f);
    CHECK(!pressed(pad, "leftTrigger") && pressed(pad, "rightTrigger"));  // analog: a light touch is a value, no press
    CHECK(axis(pad, "leftThumbstick", "xAxis") == -0.5f && axis(pad, "leftThumbstick", "yAxis") == 1.0f);
    CHECK(axis(pad, "rightThumbstick", "xAxis") == 0.25f && axis(pad, "rightThumbstick", "yAxis") == -1.0f);
    CHECK(axis(pad, "dpad", "xAxis") == -1.0f && axis(pad, "dpad", "yAxis") == 0.0f);

    // The app goes to the background with all of that held, and keys and mouse buttons beside it.
    fw::push_key(13, true);   // W
    fw::push_key(56, true);   // left Shift
    fw::push_key(57, true);   // Caps Lock: a state, no finger
    fw::push_mouse_button(fw::kMouseLeft, true);
    fw::push_mouse_button(fw::kMouseRight, true);
    CHECK(fw::key_held(13) && fw::key_held(56));
    fw::set_app_focused(false);
    CHECK(!fw::key_held(13) && !fw::key_held(56) && fw::key_held(57));
    // The events the game takes from its queue: every down has its up.
    void* const app = send(objc::lookup_class("NSApplication"), "sharedApplication");
    void* const mode = send(objc::lookup_class("NSString"), "stringWithUTF8String:", "kCFRunLoopDefaultMode");
    int balance[16] = {}, events = 0;
    while (void* ev = send(app, "nextEventMatchingMask:untilDate:inMode:dequeue:", ~uint64_t{0}, static_cast<void*>(nullptr), mode, true)) {
        const auto type = send<uint64_t>(ev, "type");
        if (type < 16) ++balance[type];
        if (++events > 100) break;
    }
    CHECK(balance[1] == 1 && balance[2] == 1);    // left mouse down, up
    CHECK(balance[3] == 1 && balance[4] == 1);    // right mouse down, up
    CHECK(balance[10] == 1 && balance[11] == 1);  // W down, up
    CHECK(balance[12] == 3);                      // Shift down, Caps Lock, Shift up
    CHECK(fw::current_virtual_gamepad_state().buttons == 0);
    for (int i = 0; i < 20 && pressed(pad, "buttonA"); ++i) {  // a short press is shown for a moment (pad_tap_logic.hpp)
        fw::main_run_loop_wait(20);
        fw::main_run_loop_tick();
    }
    CHECK(!pressed(pad, "buttonA") && !pressed(pad, "buttonX") && !pressed(pad, "leftShoulder") && value(pad, "rightTrigger") == 0.0f);
    CHECK(axis(pad, "leftThumbstick", "yAxis") == 0.0f && axis(pad, "dpad", "xAxis") == 0.0f);
    fw::set_app_focused(false);  // nothing held: nothing to let go of
    fw::set_app_focused(true);
    fw::main_run_loop_tick();
    CHECK(g_connected == 1 && g_disconnected == 0);  // the background is no unplugged pad

    // The launcher takes the pad away while a stick is held, and gives it back.
    st = {};
    st.ly = 1.0f;
    fw::set_virtual_gamepad_state(st);
    fw::main_run_loop_tick();
    CHECK(axis(pad, "leftThumbstick", "yAxis") == 1.0f);
    fw::set_gamepad_present(false);
    fw::main_run_loop_tick();
    CHECK(g_disconnected == 1 && controllers() == 0 && send(objc::lookup_class("GCController"), "current") == nullptr);
    CHECK(axis(pad, "leftThumbstick", "yAxis") == 0.0f);
    fw::main_run_loop_tick();
    CHECK(g_disconnected == 1);
    fw::set_gamepad_present(true);
    fw::main_run_loop_tick();
    CHECK(g_connected == 2 && controllers() == 1 && send(objc::lookup_class("GCController"), "current") == g_object);
    st.ly = -1.0f;
    fw::set_virtual_gamepad_state(st);
    fw::main_run_loop_tick();
    CHECK(axis(pad, "leftThumbstick", "yAxis") == -1.0f && g_connected == 2);

    flush_log();
    std::printf("pad input: %d checks, %d failed\n", g_checks, g_failed);
    std::fflush(stdout);
    _exit(g_failed ? 1 : 0);
}
