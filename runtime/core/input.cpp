// controllers through SDL: Xbox, PlayStation and Switch pads read into the console controller's report
#include "core/input.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>
#include <mutex>
#include <utility>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "core/log.h"
#include "core/stall.h"

namespace input {

namespace {

// a controller takes the lowest free port when it is plugged in and keeps it until it is unplugged
std::mutex g_lock;
bool g_sdl = false;
SDL_Gamepad* g_pads[4] = {};

void AddPad(SDL_JoystickID id) {
    for (SDL_Gamepad* pad : g_pads)
        if (pad && SDL_GetGamepadID(pad) == id) return;
    SDL_Gamepad** slot = std::find(std::begin(g_pads), std::end(g_pads), nullptr);
    if (slot == std::end(g_pads)) return;
    *slot = SDL_OpenGamepad(id);
    const char* name = *slot ? SDL_GetGamepadName(*slot) : SDL_GetError();
    LOGI("input: controller %d %s: %s", int(slot - g_pads) + 1, *slot ? "plugged in" : "failed to open", name ? name : "");
}

void RemovePad(SDL_JoystickID id) {
    for (int i = 0; i < 4; i++) {
        if (!g_pads[i] || SDL_GetGamepadID(g_pads[i]) != id) continue;
        SDL_CloseGamepad(g_pads[i]);
        g_pads[i] = nullptr;
        LOGI("input: controller %d unplugged", i + 1);
    }
}

// A controller SDL doesn't know (no mapping in its database, as for many cheap DirectInput pads) is still a joystick
// but never a gamepad, so it was ignored. It gets the layout most PC "D-input" pads share (Logitech's: X A B Y on
// buttons 0 to 3, shoulders, triggers, Back, Start, stick clicks, the D-pad on the hat). A pad laid out otherwise can
// be given its own line in gamecontrollerdb.txt next to the game, which is read first.
void MapUnknownJoystick(SDL_JoystickID id) {
    if (SDL_IsGamepad(id)) return;
    SDL_Joystick* joy = SDL_OpenJoystick(id);
    if (!joy) return;
    const int buttons = SDL_GetNumJoystickButtons(joy), axes = SDL_GetNumJoystickAxes(joy),
              hats = SDL_GetNumJoystickHats(joy);
    const char* raw = SDL_GetJoystickName(joy);
    std::string name = raw && *raw ? raw : "Controller";
    std::replace(name.begin(), name.end(), ',', ' ');
    char guid[64] = {};
    SDL_GUIDToString(SDL_GetJoystickGUID(joy), guid, sizeof(guid));
    SDL_CloseJoystick(joy);
    LOGI("input: %s (%s) has no controller layout in SDL: %d buttons, %d axes, %d hats", name.c_str(), guid, buttons,
         axes, hats);
    // a steering wheel, a flight stick or a dance mat isn't a pad
    if (buttons < 8 || axes < 2 || (hats < 1 && buttons < 12)) return;
    std::string map = std::string(guid) + "," + name + ",a:b1,b:b2,x:b0,y:b3,leftshoulder:b4,rightshoulder:b5,";
    map += buttons >= 10 ? "lefttrigger:b6,righttrigger:b7,back:b8,start:b9," : "back:b6,start:b7,";
    if (buttons >= 12) map += "leftstick:b10,rightstick:b11,";
    if (hats >= 1) map += "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,";
    else if (buttons >= 16) map += "dpup:b12,dpdown:b13,dpleft:b14,dpright:b15,";
    map += "leftx:a0,lefty:a1,";
    if (axes >= 4) map += "rightx:a2,righty:a3,";
    // SDL sends the gamepad's arrival once the mapping is in
    if (SDL_AddGamepadMapping(map.c_str()) < 0)
        LOGE("input: couldn't give %s a layout: %s", name.c_str(), SDL_GetError());
    else
        LOGI("input: %s gets the usual PC controller layout; if its buttons are mixed up, add its line to "
             "gamecontrollerdb.txt next to the game", name.c_str());
}

// once a millisecond at most, however many ports and threads read
#ifndef _WIN32
// macOS and Linux: the event queue is the main thread's, which hands the controllers' arrivals to OnDeviceEvent; the
// guest's threads only read the controllers' state afresh. Cocoa refuses to be pumped from any other thread, and on
// Linux a guest thread emptying the queue took the window's events with it: a close, a key, or the one that opens the
// game window, which the render thread waits on
void UpdatePads() {
    static uint64_t last = 0;
    uint64_t now = SDL_GetTicks();
    if (!g_sdl || now == last) return;
    last = now;
    SDL_UpdateGamepads();
}
#else
void UpdatePads() {
    static uint64_t last = 0;
    uint64_t now = SDL_GetTicks();
    if (!g_sdl || now == last) return;
    last = now;
    SDL_PumpEvents();
    SDL_Event e;
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
        else if (e.type == SDL_EVENT_JOYSTICK_ADDED) MapUnknownJoystick(e.jdevice.which);
        else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
    }
}
#endif

}  // namespace

#ifndef _WIN32
void OnDeviceEvent(const SDL_Event& e) {
    if (!g_sdl) return;
    std::lock_guard lock(g_lock);
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
    else if (e.type == SDL_EVENT_JOYSTICK_ADDED) MapUnknownJoystick(e.jdevice.which);
    else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
}
#endif

void Init() {
    if (g_sdl) return;  // started already for the game code window
    // HIDAPI takes PlayStation and Switch pads, XInput takes Xbox pads (the triggers apart), and DirectInput takes
    // every other pad: generic and cheap ones speak only DirectInput, and without it they weren't seen at all unless
    // something made them look like an Xbox pad. XInput has to be on for DirectInput to leave Xbox pads alone (it
    // would read their triggers as one axis). WGI stays on for pads XInput doesn't take. Reads come from the guest's
    // threads, so SDL's own thread takes the device notices.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        LOGE("input: SDL failed to start, no controllers: %s", SDL_GetError());
        return;
    }
    int v = SDL_GetVersion();
    LOGI("input: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
    // layouts for more controllers, from the community's gamecontrollerdb.txt, when one is next to the game
    if (const char* base = SDL_GetBasePath()) {
        const std::string db = std::string(base) + "gamecontrollerdb.txt";
        if (std::FILE* f = std::fopen(db.c_str(), "rb")) {
            std::fclose(f);
            const int added = SDL_AddGamepadMappingsFromFile(db.c_str());
            if (added < 0) LOGE("input: gamecontrollerdb.txt: %s", SDL_GetError());
            else LOGI("input: %d controller layouts from gamecontrollerdb.txt", added);
        }
    }
    std::lock_guard lock(g_lock);
    g_sdl = true;
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetJoysticks(&count)) {
        for (int i = 0; i < count; i++) MapUnknownJoystick(ids[i]);
        SDL_free(ids);
    }
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; i++) AddPad(ids[i]);
        SDL_free(ids);
    }
}

Pad Poll(int port) {
    Pad p;
    {
        // SDL looks for new controllers on whichever thread reads them: on Windows that can take long
        stall::Mark mark(stall::Kind::Pads, "reading the controllers");
        std::lock_guard lock(g_lock);
        UpdatePads();
        if (SDL_Gamepad* pad = port >= 0 && port < 4 ? g_pads[port] : nullptr) {
            p.connected = true;
            switch (SDL_GetGamepadType(pad)) {
                case SDL_GAMEPAD_TYPE_PS3:
                case SDL_GAMEPAD_TYPE_PS4:
                case SDL_GAMEPAD_TYPE_PS5: p.family = kPlayStation; break;
                case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
                case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
                case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
                case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: p.family = kNintendo; break;
                default: p.family = kXbox; break;
            }
            constexpr SDL_GamepadButton kButtons[] = {
                SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_DPAD_LEFT,
                SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START,     SDL_GAMEPAD_BUTTON_BACK,
                SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
            for (int i = 0; i < 8; i++) p.buttons |= uint16_t(SDL_GetGamepadButton(pad, kButtons[i]) << i);
            // A B X Y black white
            constexpr SDL_GamepadButton kAnalog[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                                     SDL_GAMEPAD_BUTTON_WEST,  SDL_GAMEPAD_BUTTON_NORTH,
                                                     SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
            for (int i = 0; i < 6; i++) p.analog[i] = SDL_GetGamepadButton(pad, kAnalog[i]) ? 0xFF : 0;
            auto axis = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)); };
            // 0 to 32767 into 0 to 255
            p.analog[6] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0) >> 7);
            p.analog[7] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0) >> 7);
            // SDL's sticks have y down
            // not plain negation: -32768 has no positive
            p.lx = int16_t(axis(SDL_GAMEPAD_AXIS_LEFTX));
            p.ly = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_LEFTY));
            p.rx = int16_t(axis(SDL_GAMEPAD_AXIS_RIGHTX));
            p.ry = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_RIGHTY));
        }
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

uint16_t HeldOnAnyController() {
    constexpr std::pair<SDL_GamepadButton, uint16_t> kFaceButtons[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000}, {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
        {SDL_GAMEPAD_BUTTON_WEST, 0x4000},  {SDL_GAMEPAD_BUTTON_NORTH, 0x8000}};
    std::lock_guard lock(g_lock);
    UpdatePads();
    uint16_t held = 0;
    for (SDL_Gamepad* pad : g_pads)
        for (auto [button, mask] : kFaceButtons)
            if (pad && SDL_GetGamepadButton(pad, button)) held |= mask;
    return held;
}

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    std::lock_guard lock(g_lock);
    if (port >= 0 && port < 4 && g_pads[port]) SDL_RumbleGamepad(g_pads[port], left, right, 0);
}

}  // namespace input
