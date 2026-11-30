#include "gen/recomp_types.h"

/* Hand-written replacements for SH4 functions the lifter cannot translate.
 * Each function here is excluded from generation (run_recomp.py passes this file
 * to --exclude-manual) and must also be listed in recomp_lookup_manual()
 * (src/game/sh4_game.cpp) so indirect calls reach it. Re-run
 * `run_recomp.py --recomp-only` after adding one. */

/* 0x00413880 - open an FMV cutscene (stdcall, 2 args: player object, movie path; returns HRESULT).
 * SH4 used DirectShow here. The movie player class is replaced by native playback in
 * src/game/sh4_movie.cpp (pl_mpeg); on failure SH4's caller (0x00412A50) skips the movie. */
uint32_t sh4_movie_open(uint32_t player_va, uint32_t path_va);

void sub_00413880(void) {
    g_eax = sh4_movie_open(MEM32(g_esp + 4u), MEM32(g_esp + 8u));
    g_esp += 4u + 8u;    /* ret 8 */
}
