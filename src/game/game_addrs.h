#pragma once
// Silent Hill 4: The Room — guest (game-memory) addresses used by the engine layer.
//
// Every value here is a virtual address inside SILENT HILL 4.exe (GOG build,
// sha256 eb91b7a2...a3635). A value of 0 means "not identified for SH4 yet":
// the engine feature that depends on it stays switched off and falls back to
// its generic path (plain backbuffer, D3D camera from SetTransform, etc.).
// Fill these in as SH4 reverse engineering progresses — see PORTING.md.
//
// The SH3 address each slot replaced is noted for reference only.
#include <cstdint>

namespace ga {

// Off-screen scene render targets the game draws the 3D world into.
inline constexpr uint32_t kSceneRtTex   = 0;  // uint32_t[3] D3D texture handles   (SH3 0x0072BFC0)
inline constexpr uint32_t kSceneRtIdx   = 0;  // active index into kSceneRtTex        (SH3 0x0072BFBC)
inline constexpr uint32_t kSceneRtFlag  = 0;  // non-zero while scene RT is in use     (SH3 0x0072BFD8)

// Game camera matrices (row-major float[16]).
inline constexpr uint32_t kCamProj      = 0;  // (SH3 0x0072C360)
inline constexpr uint32_t kCamView      = 0;  // (SH3 0x0072C3A0)
inline constexpr uint32_t kCamView2     = 0;  // (SH3 0x0072C3E0)
inline constexpr uint32_t kCamVp        = 0;  // (SH3 0x0072C460)

// Game's own idea of the backbuffer size: uint32_t w, h.
inline constexpr uint32_t kBackbufferWH = 0;  // (SH3 0x0072C780)

// Top-level game state; kGameStateInGame = value while the player is in control.
inline constexpr uint32_t kGameState       = 0;  // (SH3 0x00BCC660)
inline constexpr uint32_t kGameStateInGame = 5;  // (SH3 value)
inline constexpr uint32_t kSysFlags        = 0;  // bit2|bit6 = event/menu  (SH3 0x070E66A0)
inline constexpr uint32_t kUiFlagA         = 0;  // u8   (SH3 0x00BCC634)
inline constexpr uint32_t kUiFlagB         = 0;  // u32  (SH3 0x00BCC658)
inline constexpr uint32_t kUiFlagC         = 0;  // u8, full-screen UI up (SH3 0x00BCC218)

// Screen fade.
inline constexpr uint32_t kFadeType     = 0;  // u8     (SH3 0x00897E38)
inline constexpr uint32_t kFadeLevel    = 0;  // float  (SH3 0x00897E2C)

// Scene identity (used to detect camera cuts for temporal effects).
inline constexpr uint32_t kRoomId       = 0;  // u32 (SH3 0x00897E48)
inline constexpr uint32_t kStageId      = 0;  // u8  (SH3 0x070E66D9)
inline constexpr uint32_t kCamType      = 0;  // u32 (SH3 0x0712C750)

// Player light (SH3 flashlight; SH4 has no flashlight — kept for RT lighting later).
inline constexpr uint32_t kLightPtr     = 0;  // (SH3 0x00848AF4)
inline constexpr uint32_t kLightPtrAlt  = 0;  // (SH3 0x00848AF0)
inline constexpr uint32_t kLightPos     = 0;  // float[3] (SH3 0x008983E0)
inline constexpr uint32_t kLightDir     = 0;  // float[3] (SH3 0x008983D0)

// Player actor used by the pause-menu character portrait (SH3: Heather).
inline constexpr uint32_t kPortraitActor = 0; // (SH3 0x0712C100)

}  // namespace ga

// Safe readers: return 0 when the slot is not identified yet. MEM* come from
// recomp_types.h / rt.h, which every engine translation unit already includes.
#define GA32(base, off) ((base) ? MEM32((base) + (off)) : 0u)
#define GA8(base, off)  ((base) ? MEM8((base) + (off)) : static_cast<uint8_t>(0))
#define GAF(base, off)  ((base) ? MEMF((base) + (off)) : 0.0f)
