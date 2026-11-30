#include "gen/recomp_types.h"

/* Hand-written replacements for SH4 functions the lifter cannot translate.
 * Each function here is excluded from generation (run_recomp.py passes this file
 * to --exclude-manual) and must also be listed in recomp_lookup_manual()
 * (src/game/sh4_game.cpp) so indirect calls reach it. Re-run
 * `run_recomp.py --recomp-only` after adding one. */

/* 0x00413880 - open an FMV cutscene through DirectShow (stdcall, 2 args:
 * player object, movie path; returns HRESULT).
 * DirectShow is not emulated yet. The original code ignores DirectShow
 * failures and crashes on a null object, but its caller (0x00412A50) has a
 * proper failure path that releases the player and skips the movie. Report
 * E_FAIL so that path is taken. Replaced by real FMV playback later. */
void sh4_movie_open_skipped(uint32_t player_va, uint32_t path_va);

void sub_00413880(void) {
    sh4_movie_open_skipped(MEM32(g_esp + 4u), MEM32(g_esp + 8u));
    g_eax = 0x80004005u; /* E_FAIL */
    g_esp += 4u + 8u;    /* ret 8 */
}
