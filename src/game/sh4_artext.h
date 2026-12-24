#pragma once
// Arabic item text for the HD inventory. The Arabic translation (Al-Hulm Al-Mutajaddid team, installed under
// languages\arabic\data) stores its text as glyph codes for its own font page fontdata_kr.bin, already shaped and
// in screen order, so it cannot go through a Unicode font. This draws those glyphs exactly as the game would
// (same widths / kerning), from the remaster's 4x HD glyphs (remaster\font\hd_font.bin) when present.
#include <cstdint>

struct ImDrawList;

void sh4_artext_init(void);    // render thread, after the UI texture uploader is ready
bool sh4_artext_ready(void);   // Arabic selected and its files loaded

// kind 0 = item name, 1 = description body (title line dropped). align: 0 left edge at x, 1 centred on x,
// 2 right edge at x. Lines wider than max_w are shrunk to fit. Returns the drawn height (0 = nothing drawn).
float sh4_artext_draw_item(ImDrawList *dl, int item_id, int kind, float x, float y, float size, float max_w, int align,
                           uint32_t col, uint32_t shadow, float shadow_off, int max_lines);
int sh4_artext_item_lines(int item_id, int kind);
