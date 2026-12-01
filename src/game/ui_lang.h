// Localised text for the HD menus (Arabic for now).
//
// The HD screens draw English literals. ui_text() maps such a literal to the selected language and, for
// Arabic, returns it ready to draw: letters in their joined presentation forms (ImGui does no shaping) in
// right-to-left visual order, with numbers and Latin terms (DLSS, 4K ...) kept left-to-right.
#pragma once
#include <cstdint>
#include <string>

// Translated + display-ready text, or `en` itself when there is no translation / English is active.
// The returned pointer stays valid for the whole run.
const char *ui_text(const char *en);
// The translation as plain logical-order text (for formatting into a larger string), or `en`.
const char *ui_text_raw(const char *en);
// Display-ready form of an already composed string (shapes it when it holds Arabic), cached.
const char *ui_display(const char *composed);
// True when the string contains right-to-left text (draw it without letter-spacing).
bool ui_text_is_rtl(const char *s);
// True while the HD menus are shown in Arabic.
bool ui_lang_arabic(void);
// Shaping + visual ordering of an arbitrary UTF-8 string (exposed for tests).
std::string ui_shape_rtl(const std::string &utf8);
