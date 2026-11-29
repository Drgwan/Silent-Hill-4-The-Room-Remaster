// Keyboard / mouse / gamepad binding helpers (game-agnostic).
// Moved verbatim from the upstream SH3 definitive_ui.cpp.
#include "definitive_ui.h"
#include "game_config.h"
#include "../runtime/rt.h"

#include <SDL3/SDL.h>

int modern_dik_to_sdl_scancode(uint8_t dik) {
    switch (dik) {
    case 0x01u: return SDL_SCANCODE_ESCAPE;
    case 0x02u: return SDL_SCANCODE_1; case 0x03u: return SDL_SCANCODE_2; case 0x04u: return SDL_SCANCODE_3;
    case 0x05u: return SDL_SCANCODE_4; case 0x06u: return SDL_SCANCODE_5; case 0x07u: return SDL_SCANCODE_6;
    case 0x08u: return SDL_SCANCODE_7; case 0x09u: return SDL_SCANCODE_8; case 0x0Au: return SDL_SCANCODE_9;
    case 0x0Bu: return SDL_SCANCODE_0; case 0x0Cu: return SDL_SCANCODE_MINUS; case 0x0Du: return SDL_SCANCODE_EQUALS;
    case 0x0Eu: return SDL_SCANCODE_BACKSPACE; case 0x0Fu: return SDL_SCANCODE_TAB;
    case 0x10u: return SDL_SCANCODE_Q; case 0x11u: return SDL_SCANCODE_W; case 0x12u: return SDL_SCANCODE_E;
    case 0x13u: return SDL_SCANCODE_R; case 0x14u: return SDL_SCANCODE_T; case 0x15u: return SDL_SCANCODE_Y;
    case 0x16u: return SDL_SCANCODE_U; case 0x17u: return SDL_SCANCODE_I; case 0x18u: return SDL_SCANCODE_O;
    case 0x19u: return SDL_SCANCODE_P; case 0x1Au: return SDL_SCANCODE_LEFTBRACKET; case 0x1Bu: return SDL_SCANCODE_RIGHTBRACKET;
    case 0x1Cu: return SDL_SCANCODE_RETURN; case 0x1Du: return SDL_SCANCODE_LCTRL;
    case 0x1Eu: return SDL_SCANCODE_A; case 0x1Fu: return SDL_SCANCODE_S; case 0x20u: return SDL_SCANCODE_D;
    case 0x21u: return SDL_SCANCODE_F; case 0x22u: return SDL_SCANCODE_G; case 0x23u: return SDL_SCANCODE_H;
    case 0x24u: return SDL_SCANCODE_J; case 0x25u: return SDL_SCANCODE_K; case 0x26u: return SDL_SCANCODE_L;
    case 0x27u: return SDL_SCANCODE_SEMICOLON; case 0x28u: return SDL_SCANCODE_APOSTROPHE; case 0x29u: return SDL_SCANCODE_GRAVE;
    case 0x2Au: return SDL_SCANCODE_LSHIFT; case 0x2Bu: return SDL_SCANCODE_BACKSLASH;
    case 0x2Cu: return SDL_SCANCODE_Z; case 0x2Du: return SDL_SCANCODE_X; case 0x2Eu: return SDL_SCANCODE_C;
    case 0x2Fu: return SDL_SCANCODE_V; case 0x30u: return SDL_SCANCODE_B; case 0x31u: return SDL_SCANCODE_N;
    case 0x32u: return SDL_SCANCODE_M; case 0x33u: return SDL_SCANCODE_COMMA; case 0x34u: return SDL_SCANCODE_PERIOD;
    case 0x35u: return SDL_SCANCODE_SLASH; case 0x36u: return SDL_SCANCODE_RSHIFT; case 0x37u: return SDL_SCANCODE_KP_MULTIPLY;
    case 0x38u: return SDL_SCANCODE_LALT; case 0x39u: return SDL_SCANCODE_SPACE; case 0x3Au: return SDL_SCANCODE_CAPSLOCK;
    case 0x3Bu: return SDL_SCANCODE_F1; case 0x3Cu: return SDL_SCANCODE_F2; case 0x3Du: return SDL_SCANCODE_F3;
    case 0x3Eu: return SDL_SCANCODE_F4; case 0x3Fu: return SDL_SCANCODE_F5; case 0x40u: return SDL_SCANCODE_F6;
    case 0x41u: return SDL_SCANCODE_F7; case 0x42u: return SDL_SCANCODE_F8; case 0x43u: return SDL_SCANCODE_F9;
    case 0x44u: return SDL_SCANCODE_F10;
    case 0x47u: return SDL_SCANCODE_KP_7; case 0x48u: return SDL_SCANCODE_KP_8; case 0x49u: return SDL_SCANCODE_KP_9;
    case 0x4Au: return SDL_SCANCODE_KP_MINUS; case 0x4Bu: return SDL_SCANCODE_KP_4; case 0x4Cu: return SDL_SCANCODE_KP_5;
    case 0x4Du: return SDL_SCANCODE_KP_6; case 0x4Eu: return SDL_SCANCODE_KP_PLUS; case 0x4Fu: return SDL_SCANCODE_KP_1;
    case 0x50u: return SDL_SCANCODE_KP_2; case 0x51u: return SDL_SCANCODE_KP_3; case 0x52u: return SDL_SCANCODE_KP_0;
    case 0x53u: return SDL_SCANCODE_KP_PERIOD; case 0x57u: return SDL_SCANCODE_F11; case 0x58u: return SDL_SCANCODE_F12;
    case 0x9Cu: return SDL_SCANCODE_KP_ENTER; case 0x9Du: return SDL_SCANCODE_RCTRL; case 0xB5u: return SDL_SCANCODE_KP_DIVIDE;
    case 0xB8u: return SDL_SCANCODE_RALT; case 0xC7u: return SDL_SCANCODE_HOME; case 0xC8u: return SDL_SCANCODE_UP;
    case 0xC9u: return SDL_SCANCODE_PAGEUP; case 0xCBu: return SDL_SCANCODE_LEFT; case 0xCDu: return SDL_SCANCODE_RIGHT;
    case 0xCFu: return SDL_SCANCODE_END; case 0xD0u: return SDL_SCANCODE_DOWN; case 0xD1u: return SDL_SCANCODE_PAGEDOWN;
    case 0xD2u: return SDL_SCANCODE_INSERT; case 0xD3u: return SDL_SCANCODE_DELETE;
    default: return 0;
    }
}

const char *modern_dik_display_name(uint8_t dik) {
    switch (dik) {
    case 0x02u: return "1"; case 0x03u: return "2"; case 0x04u: return "3"; case 0x05u: return "4";
    case 0x06u: return "5"; case 0x07u: return "6"; case 0x08u: return "7"; case 0x09u: return "8";
    case 0x0Au: return "9"; case 0x0Bu: return "0"; case 0x0Cu: return "-"; case 0x0Du: return "=";
    case 0x0Eu: return "Backspace"; case 0x0Fu: return "Tab";
    case 0x10u: return "Q"; case 0x11u: return "W"; case 0x12u: return "E"; case 0x13u: return "R";
    case 0x14u: return "T"; case 0x15u: return "Y"; case 0x16u: return "U"; case 0x17u: return "I";
    case 0x18u: return "O"; case 0x19u: return "P"; case 0x1Au: return "["; case 0x1Bu: return "]";
    case 0x1Cu: return "Enter"; case 0x1Du: return "LCtrl";
    case 0x1Eu: return "A"; case 0x1Fu: return "S"; case 0x20u: return "D"; case 0x21u: return "F";
    case 0x22u: return "G"; case 0x23u: return "H"; case 0x24u: return "J"; case 0x25u: return "K";
    case 0x26u: return "L"; case 0x27u: return ";"; case 0x28u: return "'"; case 0x29u: return "`";
    case 0x2Au: return "LShift"; case 0x2Bu: return "\\";
    case 0x2Cu: return "Z"; case 0x2Du: return "X"; case 0x2Eu: return "C"; case 0x2Fu: return "V";
    case 0x30u: return "B"; case 0x31u: return "N"; case 0x32u: return "M"; case 0x33u: return ",";
    case 0x34u: return "."; case 0x35u: return "/"; case 0x36u: return "RShift"; case 0x37u: return "Num *";
    case 0x38u: return "LAlt"; case 0x39u: return "Space"; case 0x3Au: return "CapsLock";
    case 0x3Bu: return "F1"; case 0x3Cu: return "F2"; case 0x3Du: return "F3"; case 0x3Eu: return "F4";
    case 0x3Fu: return "F5"; case 0x40u: return "F6"; case 0x41u: return "F7"; case 0x42u: return "F8";
    case 0x43u: return "F9"; case 0x44u: return "F10"; case 0x57u: return "F11"; case 0x58u: return "F12";
    case 0x47u: return "Num 7"; case 0x48u: return "Num 8"; case 0x49u: return "Num 9"; case 0x4Au: return "Num -";
    case 0x4Bu: return "Num 4"; case 0x4Cu: return "Num 5"; case 0x4Du: return "Num 6"; case 0x4Eu: return "Num +";
    case 0x4Fu: return "Num 1"; case 0x50u: return "Num 2"; case 0x51u: return "Num 3"; case 0x52u: return "Num 0";
    case 0x53u: return "Num ."; case 0x9Cu: return "Num Enter"; case 0x9Du: return "RCtrl"; case 0xB5u: return "Num /";
    case 0xB8u: return "RAlt"; case 0xC7u: return "Home"; case 0xC8u: return "Up"; case 0xC9u: return "PgUp";
    case 0xCBu: return "Left"; case 0xCDu: return "Right"; case 0xCFu: return "End"; case 0xD0u: return "Down";
    case 0xD1u: return "PgDn"; case 0xD2u: return "Insert"; case 0xD3u: return "Delete";
    case kBindMouseLMB: return "LMB";
    case kBindMouseRMB: return "RMB";
    case kBindMouseMMB: return "MMB";
    case kBindMouseX1:  return "Mouse 4";
    case kBindMouseX2:  return "Mouse 5";
    default: return "---";
    }
}

bool modern_kb_mouse_bind_down(uint8_t code) {
    if (code == kBindMouseLMB) return rt_mouse_button_down(1);
    if (code == kBindMouseRMB) return rt_mouse_button_down(3);
    if (code == kBindMouseMMB) return rt_mouse_button_down(2);
    if (code == kBindMouseX1)  return rt_mouse_button_down(4);
    if (code == kBindMouseX2)  return rt_mouse_button_down(5);
    int sc = modern_dik_to_sdl_scancode(code);
    return (sc > 0) && dinput_key_down(sc);
}

const char *modern_pad_btn_name(uint8_t pad_btn, bool is_ps) {
    if (is_ps) {
        switch (pad_btn) {
        case PAD_SOUTH:      return "Cross (X)";
        case PAD_EAST:       return "Circle (O)";
        case PAD_WEST:       return "Square";
        case PAD_NORTH:      return "Triangle";
        case PAD_LB:         return "L1";
        case PAD_RB:         return "R1";
        case PAD_LT:         return "L2";
        case PAD_RT:         return "R2";
        case PAD_BACK:       return "Touchpad";
        case PAD_START:      return "Options";
        case PAD_L3:         return "L3";
        case PAD_R3:         return "R3";
        case PAD_DPAD_UP:    return "D-Pad Up";
        case PAD_DPAD_DOWN:  return "D-Pad Down";
        case PAD_DPAD_LEFT:  return "D-Pad Left";
        case PAD_DPAD_RIGHT: return "D-Pad Right";
        default: return "---";
        }
    }
    switch (pad_btn) {
    case PAD_SOUTH:      return "A";
    case PAD_EAST:       return "B";
    case PAD_WEST:       return "X";
    case PAD_NORTH:      return "Y";
    case PAD_LB:         return "LB";
    case PAD_RB:         return "RB";
    case PAD_LT:         return "LT";
    case PAD_RT:         return "RT";
    case PAD_BACK:       return "View";
    case PAD_START:      return "Menu";
    case PAD_L3:         return "L3";
    case PAD_R3:         return "R3";
    case PAD_DPAD_UP:    return "D-Pad Up";
    case PAD_DPAD_DOWN:  return "D-Pad Down";
    case PAD_DPAD_LEFT:  return "D-Pad Left";
    case PAD_DPAD_RIGHT: return "D-Pad Right";
    default: return "---";
    }
}
