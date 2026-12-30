#pragma once

#include <SDL.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>

enum class ThemeMode { automatic, light, dark, latte, solarized, gacki, custom };
enum class ThemeColor { background, text, highlight };

struct ThemeColors {
    std::array<SDL_Color, 3> values;

    SDL_Color& operator[](ThemeColor role) { return values[static_cast<std::size_t>(role)]; }
    SDL_Color operator[](ThemeColor role) const { return values[static_cast<std::size_t>(role)]; }
};

struct Palette {
    SDL_Color background, top, panel, border, hover, active, text, muted, accent, selection, error;
    SDL_Color openTab, indicator, heading;
};

ThemeColors defaultColors(bool light);
void updateLegacyDefaultColors(ThemeColors& colors, bool light);
ThemeColors presetColors(ThemeMode mode, bool systemLight);
Palette makePalette(const ThemeColors& colors);
bool systemUsesLightTheme();
std::string colorHex(SDL_Color color);
std::optional<SDL_Color> parseHexColor(std::string_view value);
