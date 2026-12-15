// ioquake3-eacp: eacp's key and mouse events to Q3's (Input.h).

#include "Input.h"
#include "Host.h"
#include "View.h"
#include "eacp_bridge.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace QEACP::Input
{
namespace KeyCode = eacp::Graphics::KeyCode;
using eacp::Graphics::KeyEvent;
using eacp::Graphics::KeyEventType;
using eacp::Graphics::MouseButton;
using eacp::Graphics::MouseEvent;
using eacp::Graphics::MouseEventType;

namespace
{
struct KeyMapping
{
    uint16_t code;
    keyNum_t key;
    const char* name;
};

#define QEACP_KEY(code, key) {KeyCode::code, (keyNum_t) (key), #code}

// eacp KeyCode -> Q3 key, by position. Letters, digits and punctuation take
// the character a US layout prints on the key (lowercase, unshifted), which is
// what Q3 binds them by; everything else has a K_ name. A key not listed here
// (KeyCode::Unknown, Back) is dropped, as sdl_input.c drops one it cannot
// name.
//
// Q3 keys with no eacp KeyCode at all - and so unreachable from eacp today:
// Insert (K_INS), Pause, Print Screen, Scroll Lock, Num Lock on Windows,
// F13-F15, the Menu/Application key, keypad Enter on Windows (eacp reports it
// as Return). See plan.md §5, G8.
constexpr KeyMapping keyTable[] = {
    QEACP_KEY(A, 'a'),
    QEACP_KEY(B, 'b'),
    QEACP_KEY(C, 'c'),
    QEACP_KEY(D, 'd'),
    QEACP_KEY(E, 'e'),
    QEACP_KEY(F, 'f'),
    QEACP_KEY(G, 'g'),
    QEACP_KEY(H, 'h'),
    QEACP_KEY(I, 'i'),
    QEACP_KEY(J, 'j'),
    QEACP_KEY(K, 'k'),
    QEACP_KEY(L, 'l'),
    QEACP_KEY(M, 'm'),
    QEACP_KEY(N, 'n'),
    QEACP_KEY(O, 'o'),
    QEACP_KEY(P, 'p'),
    QEACP_KEY(Q, 'q'),
    QEACP_KEY(R, 'r'),
    QEACP_KEY(S, 's'),
    QEACP_KEY(T, 't'),
    QEACP_KEY(U, 'u'),
    QEACP_KEY(V, 'v'),
    QEACP_KEY(W, 'w'),
    QEACP_KEY(X, 'x'),
    QEACP_KEY(Y, 'y'),
    QEACP_KEY(Z, 'z'),

    QEACP_KEY(Num0, '0'),
    QEACP_KEY(Num1, '1'),
    QEACP_KEY(Num2, '2'),
    QEACP_KEY(Num3, '3'),
    QEACP_KEY(Num4, '4'),
    QEACP_KEY(Num5, '5'),
    QEACP_KEY(Num6, '6'),
    QEACP_KEY(Num7, '7'),
    QEACP_KEY(Num8, '8'),
    QEACP_KEY(Num9, '9'),

    QEACP_KEY(Minus, '-'),
    QEACP_KEY(Equals, '='),
    QEACP_KEY(LeftBracket, '['),
    QEACP_KEY(RightBracket, ']'),
    QEACP_KEY(Backslash, '\\'),
    QEACP_KEY(Semicolon, ';'),
    QEACP_KEY(Quote, '\''),
    QEACP_KEY(Comma, ','),
    QEACP_KEY(Period, '.'),
    QEACP_KEY(Slash, '/'),
    // The key left of 1: cl_consoleKeys' "`" by default, so K_CONSOLE
    QEACP_KEY(Grave, '`'),

    QEACP_KEY(Space, K_SPACE),
    QEACP_KEY(Return, K_ENTER),
    QEACP_KEY(Tab, K_TAB),
    QEACP_KEY(Delete, K_BACKSPACE),
    QEACP_KEY(Escape, K_ESCAPE),
    QEACP_KEY(ForwardDelete, K_DEL),
    QEACP_KEY(CapsLock, K_CAPSLOCK),

    QEACP_KEY(LeftArrow, K_LEFTARROW),
    QEACP_KEY(RightArrow, K_RIGHTARROW),
    QEACP_KEY(UpArrow, K_UPARROW),
    QEACP_KEY(DownArrow, K_DOWNARROW),
    QEACP_KEY(Home, K_HOME),
    QEACP_KEY(End, K_END),
    QEACP_KEY(PageUp, K_PGUP),
    QEACP_KEY(PageDown, K_PGDN),

    QEACP_KEY(F1, K_F1),
    QEACP_KEY(F2, K_F2),
    QEACP_KEY(F3, K_F3),
    QEACP_KEY(F4, K_F4),
    QEACP_KEY(F5, K_F5),
    QEACP_KEY(F6, K_F6),
    QEACP_KEY(F7, K_F7),
    QEACP_KEY(F8, K_F8),
    QEACP_KEY(F9, K_F9),
    QEACP_KEY(F10, K_F10),
    QEACP_KEY(F11, K_F11),
    QEACP_KEY(F12, K_F12),

    // Q3 has one of each modifier, as SDL's table folds left and right
    QEACP_KEY(Shift, K_SHIFT),
    QEACP_KEY(RightShift, K_SHIFT),
    QEACP_KEY(Control, K_CTRL),
    QEACP_KEY(RightControl, K_CTRL),
    QEACP_KEY(Option, K_ALT),
    QEACP_KEY(RightOption, K_ALT),
#ifdef __APPLE__
    QEACP_KEY(Command, K_COMMAND),
    QEACP_KEY(RightCommand, K_COMMAND),
#else
    QEACP_KEY(Command, K_SUPER),
    QEACP_KEY(RightCommand, K_SUPER),
#endif

    QEACP_KEY(KeypadEnter, K_KP_ENTER),
    QEACP_KEY(Keypad0, K_KP_INS),
    QEACP_KEY(Keypad1, K_KP_END),
    QEACP_KEY(Keypad2, K_KP_DOWNARROW),
    QEACP_KEY(Keypad3, K_KP_PGDN),
    QEACP_KEY(Keypad4, K_KP_LEFTARROW),
    QEACP_KEY(Keypad5, K_KP_5),
    QEACP_KEY(Keypad6, K_KP_RIGHTARROW),
    QEACP_KEY(Keypad7, K_KP_HOME),
    QEACP_KEY(Keypad8, K_KP_UPARROW),
    QEACP_KEY(Keypad9, K_KP_PGUP),
    QEACP_KEY(KeypadDecimal, K_KP_DEL),
    QEACP_KEY(KeypadPlus, K_KP_PLUS),
    QEACP_KEY(KeypadMinus, K_KP_MINUS),
    QEACP_KEY(KeypadMultiply, K_KP_STAR),
    QEACP_KEY(KeypadDivide, K_KP_SLASH),
    // The Mac keypad's Clear sits where Num Lock is, as SDL's NUMLOCKCLEAR
    QEACP_KEY(KeypadClear, K_KP_NUMLOCK),
    QEACP_KEY(KeypadEquals, K_KP_EQUALS),
};

#undef QEACP_KEY

keyNum_t translate(uint16_t code)
{
    for (const auto& mapping: keyTable)
        if (mapping.code == code)
            return mapping.key;

    return (keyNum_t) 0;
}

// UTF-8 to UTF-32, one code point at a time, as SDL_TEXTINPUT was decoded.
std::vector<int> decodeUtf8(const std::string& text)
{
    auto points = std::vector<int> {};
    auto i = size_t {0};

    while (i < text.size())
    {
        const auto lead = static_cast<unsigned char>(text[i]);
        auto length = size_t {1};
        auto point = 0;

        if (lead < 0x80)
            point = lead;
        else if ((lead & 0xE0) == 0xC0)
            length = 2, point = lead & 0x1F;
        else if ((lead & 0xF0) == 0xE0)
            length = 3, point = lead & 0x0F;
        else if ((lead & 0xF8) == 0xF0)
            length = 4, point = lead & 0x07;
        else
        {
            ++i;
            continue;
        }

        if (i + length > text.size())
            break;

        for (auto j = size_t {1}; j < length; ++j)
            point = (point << 6) | (static_cast<unsigned char>(text[i + j]) & 0x3F);

        points.push_back(point);
        i += length;
    }

    return points;
}

// Fractions of a count or of a wheel line, carried to the next event so slow
// movement and a precision touchpad's small steps are not lost to rounding.
float motionRemainderX = 0.f;
float motionRemainderY = 0.f;
float wheelRemainder = 0.f;

eacp::Graphics::ModifierKeys heldModifiers;
} // namespace

void keyEvent(const KeyEvent& event, bool down)
{
    const auto key = translate(event.keyCode);

    if (key != 0)
        QEACP_KeyEvent(key, down ? 1 : 0, event.isRepeat ? 1 : 0);

    if (!down)
        return;

    // The text the key typed on the user's layout, dead keys and all, after
    // the key itself - the order SDL_KEYDOWN and SDL_TEXTINPUT arrived in.
    for (auto point: decodeUtf8(event.characters))
        QEACP_CharEvent(point);
}

void mouseButton(const MouseEvent& event, bool down)
{
    auto key = K_MOUSE1;

    switch (event.button)
    {
        case MouseButton::Left:
            key = K_MOUSE1;
            break;
        case MouseButton::Right:
            key = K_MOUSE2;
            break;
        case MouseButton::Middle:
            key = K_MOUSE3;
            break;
        case MouseButton::Other:
            // eacp has one "other" button, so MOUSE4 and MOUSE5 cannot be told
            // apart (G8); Windows does not deliver them at all yet.
            key = K_MOUSE4;
            break;
    }

    QEACP_KeyEvent(key, down ? 1 : 0, 0);
}

void mouseMotion(const MouseEvent& event)
{
    // The device's own counts, unaccelerated - what SDL's relative mode gave,
    // and what sensitivity has always been tuned against.
    motionRemainderX += event.rawDelta.x;
    motionRemainderY += event.rawDelta.y;

    const auto dx = static_cast<int>(std::trunc(motionRemainderX));
    const auto dy = static_cast<int>(std::trunc(motionRemainderY));

    motionRemainderX -= static_cast<float>(dx);
    motionRemainderY -= static_cast<float>(dy);

    QEACP_MouseMotion(dx, dy);
}

void touchAsMouse(const MouseEvent& event, float width, float height)
{
    // eacp's first finger, handed over as the left button: positions only,
    // rawDelta stays zero (a touch screen has no device movement). The engine
    // puts the menu's cursor under the finger (in_eacp.c).
    auto phase = QEACP_TOUCH_MOVE;

    if (event.type == MouseEventType::Down)
        phase = QEACP_TOUCH_DOWN;
    else if (event.type == MouseEventType::Up)
        phase = QEACP_TOUCH_UP;

    const auto x = width > 0.f ? event.pos.x / width : 0.f;
    const auto y = height > 0.f ? event.pos.y / height : 0.f;

    QEACP_TouchPointer(phase, x, y, event.delta.x, event.delta.y);
}

void mouseWheel(const MouseEvent& event)
{
    // Lines for a notched wheel; points for a trackpad, which are scaled to
    // roughly a line per 10 points so a swipe is not a hundred wheel clicks.
    // Positive y is "content down", i.e. the wheel turned up.
    const auto lines = event.preciseScrolling ? event.delta.y / 10.f : event.delta.y;

    wheelRemainder += lines;

    while (wheelRemainder >= 1.f)
    {
        QEACP_KeyEvent(K_MWHEELUP, 1, 0);
        QEACP_KeyEvent(K_MWHEELUP, 0, 0);
        wheelRemainder -= 1.f;
    }

    while (wheelRemainder <= -1.f)
    {
        QEACP_KeyEvent(K_MWHEELDOWN, 1, 0);
        QEACP_KeyEvent(K_MWHEELDOWN, 0, 0);
        wheelRemainder += 1.f;
    }
}

void setFocus(bool focused)
{
    Host::setFocused(focused);
    heldModifiers = {};
    QEACP_FocusChanged(focused ? 1 : 0);
}

void syncModifiers(const eacp::Graphics::ModifierKeys& modifiers)
{
#ifdef __APPLE__
    auto sync = [](bool was, bool is, keyNum_t key)
    {
        if (was != is)
            QEACP_KeyEvent(key, is ? 1 : 0, 0);
    };

    sync(heldModifiers.shift, modifiers.shift, K_SHIFT);
    sync(heldModifiers.control, modifiers.control, K_CTRL);
    sync(heldModifiers.alt, modifiers.alt, K_ALT);
    sync(heldModifiers.command, modifiers.command, K_COMMAND);

    heldModifiers = modifiers;
#else
    (void) modifiers;
#endif
}
} // namespace QEACP::Input

/*
-----------------------------------------------------------------------------
in_eacpSelfTest: the key table, the character path and the mouse buttons and
wheel, end to end from eacp's own dispatch - a synthetic KeyEvent or
MouseEvent handed to the view exactly as the platform hands one - to what
in_eacp.c would queue for the engine. Run from the console.
-----------------------------------------------------------------------------
*/
namespace
{
using namespace QEACP;

struct SelfTest
{
    int failures = 0;
    int checks = 0;

    void print(const std::string& line) { QEACP_Print((line + "\n").c_str()); }

    void expect(const char* what,
                const std::vector<qeacpCaptured_t>& got,
                const std::vector<qeacpCaptured_t>& want)
    {
        ++checks;

        auto same = got.size() == want.size();

        for (size_t i = 0; same && i < got.size(); ++i)
            same = got[i].type == want[i].type && got[i].value == want[i].value
                   && got[i].down == want[i].down;

        if (same)
            return;

        ++failures;

        auto describe = [](const std::vector<qeacpCaptured_t>& events)
        {
            auto text = std::string {};

            for (const auto& e: events)
            {
                char buffer[48];
                std::snprintf(buffer,
                              sizeof(buffer),
                              " %s%d%s",
                              e.type == 1 ? "key " : "char ",
                              e.value,
                              e.type == 1 ? (e.down ? " down" : " up") : "");
                text += buffer;
            }

            return text.empty() ? std::string(" (nothing)") : text;
        };

        print(std::string("  FAIL ") + what + ": got" + describe(got) + ", want"
              + describe(want));
    }
};

std::vector<qeacpCaptured_t> capture(const std::function<void()>& action)
{
    QEACP_CaptureBegin();
    action();

    qeacpCaptured_t events[64];
    const auto count = QEACP_CaptureEnd(events, 64);

    return {events, events + count};
}

eacp::Graphics::KeyEvent makeKey(uint16_t code, bool down, const char* text = "")
{
    auto event = eacp::Graphics::KeyEvent {};
    event.keyCode = code;
    event.type = down ? eacp::Graphics::KeyEventType::Down
                      : eacp::Graphics::KeyEventType::Up;
    event.characters = down ? text : "";
    return event;
}
} // namespace

extern "C" int QEACP_Host_InputSelfTest(void)
{
    namespace KeyCode = eacp::Graphics::KeyCode;

    auto* view = Host::view();

    if (view == nullptr)
    {
        QEACP_Print("in_eacpSelfTest: no view\n");
        return 1;
    }

    auto test = SelfTest {};
    auto key = [](int value, bool down) { return qeacpCaptured_t {1, value, down ? 1 : 0}; };
    auto chr = [](int value) { return qeacpCaptured_t {2, value, 0}; };

    // Every table entry: press and release through the view's dispatch.
    // The table itself is the expectation, apart from the console key.
    for (const auto& mapping: Input::keyTable)
    {
        const auto want = mapping.code == KeyCode::Grave ? (int) K_CONSOLE : (int) mapping.key;

        // Backspace also types ^H, which the console edits with (as on SDL)
        auto wantDown = std::vector<qeacpCaptured_t> {key(want, true)};
        if (want == K_BACKSPACE)
            wantDown.push_back(chr('h' - 'a' + 1));

        auto got = capture([&] { view->dispatchKeyEvent(makeKey(mapping.code, true)); });
        test.expect(mapping.name, got, wantDown);

        got = capture([&] { view->dispatchKeyEvent(makeKey(mapping.code, false)); });
        test.expect(mapping.name, got, {key(want, false)});
    }

    // Spot checks of the positional numbers against keycodes.h, so a table
    // typo that is consistently wrong is still caught.
    {
        auto got = capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::W, true, "w")); });
        test.expect("W types w", got, {key('w', true), chr('w')});
        capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::W, false)); });

        // AZERTY: the key in W's place types z but binds as w
        got = capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::W, true, "z")); });
        test.expect("W on AZERTY", got, {key('w', true), chr('z')});
        capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::W, false)); });

        got = capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Escape, true, "\x1b")); });
        test.expect("Escape (its control character dropped)", got, {key(K_ESCAPE, true)});
        capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Escape, false)); });

        got = capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Delete, true, "\b")); });
        test.expect("Backspace", got, {key(K_BACKSPACE, true), chr('h' - 'a' + 1)});
        capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Delete, false)); });

        // The console key types nothing; a "~" typed by any key opens it
        got = capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Grave, true, "`")); });
        test.expect("console key", got, {key(K_CONSOLE, true)});
        capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Grave, false)); });

        got = capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Num4, true, "\xC3\xA9")); });
        test.expect("UTF-8 text (e acute)", got, {key('4', true), chr(0xE9)});
        capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Num4, false)); });

        got = capture([&] { view->dispatchKeyEvent(makeKey(KeyCode::Unknown, true)); });
        test.expect("an unknown key", got, {});
    }

    // Mouse buttons and the wheel, through the view's mouse dispatch
    {
        const auto bounds = view->getLocalBounds();
        const auto centre = eacp::Graphics::Point {bounds.w * 0.5f, bounds.h * 0.5f};

        auto mouse = [&](eacp::Graphics::MouseEventType type,
                         eacp::Graphics::MouseButton button)
        {
            auto event = eacp::Graphics::MouseEvent {};
            event.type = type;
            event.button = button;
            event.pos = centre;
            event.downPos = centre;
            return event;
        };

        using eacp::Graphics::MouseButton;
        using eacp::Graphics::MouseEventType;

        const struct
        {
            MouseButton button;
            keyNum_t key;
            const char* name;
        } buttons[] = {{MouseButton::Left, K_MOUSE1, "mouse left"},
                       {MouseButton::Right, K_MOUSE2, "mouse right"},
                       {MouseButton::Middle, K_MOUSE3, "mouse middle"},
                       {MouseButton::Other, K_MOUSE4, "mouse other"}};

        for (const auto& b: buttons)
        {
            auto got = capture(
                [&]
                {
                    view->dispatchMouseEvent(mouse(MouseEventType::Down, b.button));
                    view->dispatchMouseEvent(mouse(MouseEventType::Up, b.button));
                });
            test.expect(b.name, got, {key(b.key, true), key(b.key, false)});
        }

        auto wheel = [&](float y)
        {
            auto event = mouse(MouseEventType::Wheel, MouseButton::Left);
            event.delta = {0.f, y};
            view->dispatchMouseEvent(event);
        };

        auto got = capture([&] { wheel(1.f); });
        test.expect("wheel up", got, {key(K_MWHEELUP, true), key(K_MWHEELUP, false)});

        got = capture([&] { wheel(-2.f); });
        test.expect("wheel down x2",
                    got,
                    {key(K_MWHEELDOWN, true),
                     key(K_MWHEELDOWN, false),
                     key(K_MWHEELDOWN, true),
                     key(K_MWHEELDOWN, false)});
    }

    char summary[96];
    std::snprintf(summary,
                  sizeof(summary),
                  "in_eacpSelfTest: %d checks, %d failed (%d table entries)\n",
                  test.checks,
                  test.failures,
                  (int) (sizeof(Input::keyTable) / sizeof(Input::keyTable[0])));
    QEACP_Print(summary);

    return test.failures;
}
