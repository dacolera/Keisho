/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2024 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
/* Altered for SDL3 by the Keisho project, from the ps5-payload-dev SDL2 port
   (https://github.com/ps5-payload-dev/SDL, branch release-2.30.x-ps5).

   One gamepad per logged-in user, read through scePad. Only works while the
   program is the foreground application (a bigapp launched by the homebrew
   loader); a background payload gets 0x809b0081 from scePadOpen. */

#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_PS5

#include "../SDL_sysjoystick.h"
#include "../SDL_joystick_c.h"

#define PS5_MAX_USERS              4
#define PS5_PAD_PORT_TYPE_STANDARD 0

#define PS5_PAD_BUTTON_L3        0x00000002u
#define PS5_PAD_BUTTON_R3        0x00000004u
#define PS5_PAD_BUTTON_OPTIONS   0x00000008u
#define PS5_PAD_BUTTON_UP        0x00000010u
#define PS5_PAD_BUTTON_RIGHT     0x00000020u
#define PS5_PAD_BUTTON_DOWN      0x00000040u
#define PS5_PAD_BUTTON_LEFT      0x00000080u
#define PS5_PAD_BUTTON_L2        0x00000100u
#define PS5_PAD_BUTTON_R2        0x00000200u
#define PS5_PAD_BUTTON_L1        0x00000400u
#define PS5_PAD_BUTTON_R1        0x00000800u
#define PS5_PAD_BUTTON_TRIANGLE  0x00001000u
#define PS5_PAD_BUTTON_CIRCLE    0x00002000u
#define PS5_PAD_BUTTON_CROSS     0x00004000u
#define PS5_PAD_BUTTON_SQUARE    0x00008000u
#define PS5_PAD_BUTTON_TOUCH_PAD 0x00100000u

typedef struct PS5_PadTouch
{
    uint16_t x;
    uint16_t y;
    uint8_t finger;
    uint8_t pad[3];
} PS5_PadTouch;

typedef struct PS5_PadTouchData
{
    uint8_t fingers;
    uint8_t pad1[3];
    uint32_t pad2;
    PS5_PadTouch touch[2];
} PS5_PadTouchData;

typedef struct PS5_PadColor
{
    uint8_t r, g, b, a;
} PS5_PadColor;

typedef struct PS5_PadVibration
{
    uint8_t large_motor;
    uint8_t small_motor;
} PS5_PadVibration;

typedef struct PS5_PadData
{
    uint32_t buttons;
    struct { uint8_t x, y; } left_stick;
    struct { uint8_t x, y; } right_stick;
    struct { uint8_t l2, r2; } analog_buttons;
    uint16_t padding;
    struct { float x, y, z, w; } quat;
    struct { float x, y, z; } vel;
    struct { float x, y, z; } accel;
    PS5_PadTouchData touch;
    uint8_t connected;
    uint64_t timestamp;
    uint8_t ext[16];
    uint8_t count;
    uint8_t unknown[15];
} PS5_PadData;

int scePadInit(void);
int scePadOpen(int user_id, int type, int index, void *param);
int scePadReadState(int handle, PS5_PadData *data);
int scePadSetLightBar(int handle, const PS5_PadColor *color);
int scePadSetVibrationMode(int handle, int mode);
int scePadSetVibration(int handle, const PS5_PadVibration *vib);
int scePadClose(int handle);
int sceUserServiceInitialize(void *);
int sceUserServiceGetLoginUserIdList(int user_ids[PS5_MAX_USERS]);
int sceUserServiceGetUserName(int user_id, char *name, size_t size);

enum
{
    PS5_AXIS_LX,
    PS5_AXIS_LY,
    PS5_AXIS_RX,
    PS5_AXIS_RY,
    PS5_AXIS_L2,
    PS5_AXIS_R2,
    PS5_AXIS_COUNT
};

/* The PS and Create buttons belong to the system and never reach a homebrew.
   The whole touchpad click stands in for Back (the arcade Coin). Guide is left
   defined but unused now that the pause menu is L3+R3; these bits are virtual,
   not scePad's. */
#define PS5_VIRTUAL_BACK  0x40000000u
#define PS5_VIRTUAL_GUIDE 0x80000000u
#define PS5_TOUCH_WIDTH   1920

/* Button order, which GetGamepadMapping below refers to by index. */
static const Uint32 ps5_buttons[] = {
    PS5_PAD_BUTTON_CROSS,     /* 0  a */
    PS5_PAD_BUTTON_CIRCLE,    /* 1  b */
    PS5_PAD_BUTTON_SQUARE,    /* 2  x */
    PS5_PAD_BUTTON_TRIANGLE,  /* 3  y */
    PS5_VIRTUAL_BACK,         /* 4  back  (touchpad click, left half) */
    PS5_PAD_BUTTON_OPTIONS,   /* 5  start */
    PS5_PAD_BUTTON_L3,        /* 6  leftstick */
    PS5_PAD_BUTTON_R3,        /* 7  rightstick */
    PS5_PAD_BUTTON_L1,        /* 8  leftshoulder */
    PS5_PAD_BUTTON_R1,        /* 9  rightshoulder */
    PS5_PAD_BUTTON_UP,        /* 10 dpup */
    PS5_PAD_BUTTON_DOWN,      /* 11 dpdown */
    PS5_PAD_BUTTON_LEFT,      /* 12 dpleft */
    PS5_PAD_BUTTON_RIGHT,     /* 13 dpright */
    PS5_VIRTUAL_GUIDE,        /* 14 guide (touchpad click, right half) */
};

typedef struct PS5_PadContext
{
    int user_id;
    int handle;
    SDL_JoystickID instance_id; /* 0 when no user is in this slot */
    char name[64];
    PS5_PadData last;
    Uint32 touch_button; /* which virtual button the current touchpad click is */
} PS5_PadContext;

static PS5_PadContext ps5_pads[PS5_MAX_USERS];
static Uint64 ps5_last_detect_ns;

static Sint16 PS5_Stick(Uint8 value)
{
    /* 0..255, centre 128, to -32768..32767 */
    const int scaled = ((int)value - 128) * 256 + ((int)value - 128) * 2;
    return (Sint16)SDL_clamp(scaled, -32768, 32767);
}

static Sint16 PS5_Trigger(Uint8 value)
{
    /* 0..255 to the joystick axis' full -32768..32767, as SDL's own PS5
       driver reports a trigger: the gamepad mapping reads a trigger axis
       over the whole range, so 0 here would be a trigger held half way. */
    return (Sint16)((int)value * 257 - 32768);
}

static PS5_PadContext *PS5_GetDevice(int device_index)
{
    int n = 0;
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        if (ps5_pads[i].instance_id == 0) {
            continue;
        }
        if (n++ == device_index) {
            return &ps5_pads[i];
        }
    }
    return NULL;
}

static PS5_PadContext *PS5_GetContext(SDL_Joystick *joystick)
{
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        if (ps5_pads[i].instance_id != 0 && ps5_pads[i].instance_id == joystick->instance_id) {
            return &ps5_pads[i];
        }
    }
    return NULL;
}

static void PS5_JoystickDetect(void)
{
    /* SDL asks every frame; the login list only changes when a user signs in
       or out, so look once a second. */
    const Uint64 now = SDL_GetTicksNS();
    if (ps5_last_detect_ns != 0 && now - ps5_last_detect_ns < SDL_NS_PER_SECOND) {
        return;
    }
    ps5_last_detect_ns = now;

    int user_ids[PS5_MAX_USERS];
    if (sceUserServiceGetLoginUserIdList(user_ids) != 0) {
        return;
    }
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        PS5_PadContext *ctx = &ps5_pads[i];
        if (user_ids[i] == ctx->user_id) {
            continue;
        }
        if (ctx->instance_id != 0) {
            SDL_PrivateJoystickRemoved(ctx->instance_id);
            if (ctx->handle >= 0) {
                scePadClose(ctx->handle);
            }
            ctx->instance_id = 0;
            ctx->handle = -1;
            ctx->name[0] = '\0';
        }
        ctx->user_id = user_ids[i];
        if (user_ids[i] != -1) {
            if (sceUserServiceGetUserName(user_ids[i], ctx->name, sizeof(ctx->name)) != 0) {
                SDL_snprintf(ctx->name, sizeof(ctx->name), "PS5 user %08x", user_ids[i]);
            }
            SDL_zero(ctx->last);
            ctx->instance_id = SDL_GetNextObjectID();
            SDL_PrivateJoystickAdded(ctx->instance_id);
        }
    }
}

static bool PS5_JoystickInit(void)
{
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        ps5_pads[i].user_id = -1;
        ps5_pads[i].handle = -1;
        ps5_pads[i].instance_id = 0;
        ps5_pads[i].name[0] = '\0';
    }
    ps5_last_detect_ns = 0;

    const int err = sceUserServiceInitialize(NULL);
    if (err != 0 && err != (int)0x80960003) { /* already initialised */
        return SDL_SetError("sceUserServiceInitialize: 0x%08x", (unsigned)err);
    }
    if (scePadInit() != 0) {
        return SDL_SetError("scePadInit failed");
    }
    PS5_JoystickDetect();
    return true;
}

static int PS5_JoystickGetCount(void)
{
    int n = 0;
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        n += ps5_pads[i].instance_id != 0;
    }
    return n;
}

static bool PS5_JoystickIsDevicePresent(Uint16 vendor_id, Uint16 product_id, Uint16 version, const char *name)
{
    return false;
}

static const char *PS5_JoystickGetDeviceName(int device_index)
{
    PS5_PadContext *ctx = PS5_GetDevice(device_index);
    return ctx ? ctx->name : NULL;
}

static const char *PS5_JoystickGetDevicePath(int device_index)
{
    return NULL;
}

static int PS5_JoystickGetDeviceSteamVirtualGamepadSlot(int device_index)
{
    return -1;
}

static int PS5_JoystickGetDevicePlayerIndex(int device_index)
{
    for (int i = 0, n = 0; i < PS5_MAX_USERS; i++) {
        if (ps5_pads[i].instance_id != 0 && n++ == device_index) {
            return i;
        }
    }
    return -1;
}

static void PS5_JoystickSetDevicePlayerIndex(int device_index, int player_index)
{
}

static SDL_GUID PS5_JoystickGetDeviceGUID(int device_index)
{
    /* The DualSense's USB ids, so mappings keyed on it apply. */
    return SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_UNKNOWN, 0x054c, 0x0ce6, 0, NULL,
                                  "PS5 Controller", 'p', 0);
}

static SDL_JoystickID PS5_JoystickGetDeviceInstanceID(int device_index)
{
    PS5_PadContext *ctx = PS5_GetDevice(device_index);
    return ctx ? ctx->instance_id : 0;
}

static bool PS5_JoystickOpen(SDL_Joystick *joystick, int device_index)
{
    PS5_PadContext *ctx = PS5_GetDevice(device_index);
    if (!ctx) {
        return SDL_SetError("PS5: no gamepad at index %d", device_index);
    }
    ctx->handle = scePadOpen(ctx->user_id, PS5_PAD_PORT_TYPE_STANDARD, 0, NULL);
    if (ctx->handle < 0) {
        return SDL_SetError("scePadOpen: 0x%08x (is this the foreground application?)",
                            (unsigned)ctx->handle);
    }
    scePadSetVibrationMode(ctx->handle, 2);
    SDL_zero(ctx->last);
    ctx->last.left_stick.x = ctx->last.left_stick.y = 128;
    ctx->last.right_stick.x = ctx->last.right_stick.y = 128;
    /* Not 0, so the first update reports the triggers at rest. */
    ctx->last.analog_buttons.l2 = ctx->last.analog_buttons.r2 = 1;

    joystick->nbuttons = (int)SDL_arraysize(ps5_buttons);
    joystick->naxes = PS5_AXIS_COUNT;
    joystick->nhats = 1;
    SDL_SetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_RGB_LED_BOOLEAN, true);
    SDL_SetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, true);
    return true;
}

static bool PS5_JoystickRumble(SDL_Joystick *joystick, Uint16 low_frequency_rumble, Uint16 high_frequency_rumble)
{
    PS5_PadContext *ctx = PS5_GetContext(joystick);
    if (!ctx || ctx->handle < 0) {
        return SDL_SetError("PS5: gamepad not open");
    }
    const PS5_PadVibration vib = { (uint8_t)(low_frequency_rumble >> 8), (uint8_t)(high_frequency_rumble >> 8) };
    return scePadSetVibration(ctx->handle, &vib) == 0 || SDL_SetError("scePadSetVibration failed");
}

static bool PS5_JoystickRumbleTriggers(SDL_Joystick *joystick, Uint16 left_rumble, Uint16 right_rumble)
{
    return SDL_Unsupported();
}

static bool PS5_JoystickSetLED(SDL_Joystick *joystick, Uint8 red, Uint8 green, Uint8 blue)
{
    PS5_PadContext *ctx = PS5_GetContext(joystick);
    if (!ctx || ctx->handle < 0) {
        return SDL_SetError("PS5: gamepad not open");
    }
    const PS5_PadColor color = { red, green, blue, 255 };
    return scePadSetLightBar(ctx->handle, &color) == 0 || SDL_SetError("scePadSetLightBar failed");
}

static bool PS5_JoystickSendEffect(SDL_Joystick *joystick, const void *data, int size)
{
    return SDL_Unsupported();
}

static bool PS5_JoystickSetSensorsEnabled(SDL_Joystick *joystick, bool enabled)
{
    return SDL_Unsupported();
}

static void PS5_JoystickUpdate(SDL_Joystick *joystick)
{
    PS5_PadContext *ctx = PS5_GetContext(joystick);
    if (!ctx || ctx->handle < 0) {
        return;
    }
    PS5_PadData pad;
    SDL_zero(pad);
    if (scePadReadState(ctx->handle, &pad) != 0) {
        return;
    }
    const Uint64 timestamp = SDL_GetTicksNS();

    if (pad.left_stick.x != ctx->last.left_stick.x) {
        SDL_SendJoystickAxis(timestamp, joystick, PS5_AXIS_LX, PS5_Stick(pad.left_stick.x));
    }
    if (pad.left_stick.y != ctx->last.left_stick.y) {
        SDL_SendJoystickAxis(timestamp, joystick, PS5_AXIS_LY, PS5_Stick(pad.left_stick.y));
    }
    if (pad.right_stick.x != ctx->last.right_stick.x) {
        SDL_SendJoystickAxis(timestamp, joystick, PS5_AXIS_RX, PS5_Stick(pad.right_stick.x));
    }
    if (pad.right_stick.y != ctx->last.right_stick.y) {
        SDL_SendJoystickAxis(timestamp, joystick, PS5_AXIS_RY, PS5_Stick(pad.right_stick.y));
    }
    if (pad.analog_buttons.l2 != ctx->last.analog_buttons.l2) {
        SDL_SendJoystickAxis(timestamp, joystick, PS5_AXIS_L2, PS5_Trigger(pad.analog_buttons.l2));
    }
    if (pad.analog_buttons.r2 != ctx->last.analog_buttons.r2) {
        SDL_SendJoystickAxis(timestamp, joystick, PS5_AXIS_R2, PS5_Trigger(pad.analog_buttons.r2));
    }

    /* The whole touchpad click is Back (the arcade Coin), wherever the finger
       lands. The pause menu moved to L3+R3, so the right-half Guide split is
       gone. */
    if (pad.buttons & PS5_PAD_BUTTON_TOUCH_PAD) {
        pad.buttons |= PS5_VIRTUAL_BACK;
    }
    ctx->touch_button = 0;
    pad.buttons &= ~PS5_PAD_BUTTON_TOUCH_PAD;

    const Uint32 changed = pad.buttons ^ ctx->last.buttons;
    if (changed != 0) {
        for (int i = 0; i < (int)SDL_arraysize(ps5_buttons); i++) {
            if (changed & ps5_buttons[i]) {
                SDL_SendJoystickButton(timestamp, joystick, (Uint8)i, (pad.buttons & ps5_buttons[i]) != 0);
            }
        }
        Uint8 hat = SDL_HAT_CENTERED;
        if (pad.buttons & PS5_PAD_BUTTON_UP) {
            hat |= SDL_HAT_UP;
        }
        if (pad.buttons & PS5_PAD_BUTTON_DOWN) {
            hat |= SDL_HAT_DOWN;
        }
        if (pad.buttons & PS5_PAD_BUTTON_LEFT) {
            hat |= SDL_HAT_LEFT;
        }
        if (pad.buttons & PS5_PAD_BUTTON_RIGHT) {
            hat |= SDL_HAT_RIGHT;
        }
        SDL_SendJoystickHat(timestamp, joystick, 0, hat);
    }
    ctx->last = pad;
}

static void PS5_JoystickClose(SDL_Joystick *joystick)
{
    PS5_PadContext *ctx = PS5_GetContext(joystick);
    if (ctx && ctx->handle >= 0) {
        scePadClose(ctx->handle);
        ctx->handle = -1;
    }
}

static void PS5_JoystickQuit(void)
{
    for (int i = 0; i < PS5_MAX_USERS; i++) {
        if (ps5_pads[i].handle >= 0) {
            scePadClose(ps5_pads[i].handle);
        }
        ps5_pads[i].handle = -1;
        ps5_pads[i].instance_id = 0;
        ps5_pads[i].user_id = -1;
    }
}

static bool PS5_JoystickGetGamepadMapping(int device_index, SDL_GamepadMapping *out)
{
    if (!PS5_GetDevice(device_index)) {
        return false;
    }
#define PS5_BUTTON(field, index) out->field.kind = EMappingKind_Button; out->field.target = (index)
#define PS5_AXIS(field, index)   out->field.kind = EMappingKind_Axis;   out->field.target = (index)
    PS5_BUTTON(a, 0);
    PS5_BUTTON(b, 1);
    PS5_BUTTON(x, 2);
    PS5_BUTTON(y, 3);
    PS5_BUTTON(back, 4);
    PS5_BUTTON(guide, 14);
    PS5_BUTTON(start, 5);
    PS5_BUTTON(leftstick, 6);
    PS5_BUTTON(rightstick, 7);
    PS5_BUTTON(leftshoulder, 8);
    PS5_BUTTON(rightshoulder, 9);
    PS5_BUTTON(dpup, 10);
    PS5_BUTTON(dpdown, 11);
    PS5_BUTTON(dpleft, 12);
    PS5_BUTTON(dpright, 13);
    PS5_AXIS(leftx, PS5_AXIS_LX);
    PS5_AXIS(lefty, PS5_AXIS_LY);
    PS5_AXIS(rightx, PS5_AXIS_RX);
    PS5_AXIS(righty, PS5_AXIS_RY);
    PS5_AXIS(lefttrigger, PS5_AXIS_L2);
    PS5_AXIS(righttrigger, PS5_AXIS_R2);
#undef PS5_BUTTON
#undef PS5_AXIS
    return true;
}

SDL_JoystickDriver SDL_PS5_JoystickDriver = {
    PS5_JoystickInit,
    PS5_JoystickGetCount,
    PS5_JoystickDetect,
    PS5_JoystickIsDevicePresent,
    PS5_JoystickGetDeviceName,
    PS5_JoystickGetDevicePath,
    PS5_JoystickGetDeviceSteamVirtualGamepadSlot,
    PS5_JoystickGetDevicePlayerIndex,
    PS5_JoystickSetDevicePlayerIndex,
    PS5_JoystickGetDeviceGUID,
    PS5_JoystickGetDeviceInstanceID,
    PS5_JoystickOpen,
    PS5_JoystickRumble,
    PS5_JoystickRumbleTriggers,
    PS5_JoystickSetLED,
    PS5_JoystickSendEffect,
    PS5_JoystickSetSensorsEnabled,
    PS5_JoystickUpdate,
    PS5_JoystickClose,
    PS5_JoystickQuit,
    PS5_JoystickGetGamepadMapping
};

#endif /* SDL_JOYSTICK_PS5 */
