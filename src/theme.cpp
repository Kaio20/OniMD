#include "theme.hpp"

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace {

SDL_Color mix(SDL_Color from, SDL_Color to, double amount)
{
    const auto channel = [amount](Uint8 a, Uint8 b) {
        return static_cast<Uint8>(std::lround(a + (b - a) * amount));
    };
    return {channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b), 255};
}

double luminance(SDL_Color color)
{
    const auto linear = [](Uint8 channel) {
        const double value = channel / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.r) + 0.7152 * linear(color.g) + 0.0722 * linear(color.b);
}

double contrast(SDL_Color ink, SDL_Color paper)
{
    const auto a = luminance(ink);
    const auto b = luminance(paper);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

SDL_Color legible(SDL_Color color, SDL_Color background, SDL_Color panel, double target)
{
    const auto ratio = [&](SDL_Color candidate) {
        return std::min(contrast(candidate, background), contrast(candidate, panel));
    };
    if (ratio(color) >= target) return color;

    constexpr SDL_Color black{0, 0, 0, 255};
    constexpr SDL_Color white{255, 255, 255, 255};
    const auto endpoint = ratio(white) > ratio(black) ? white : black;
    for (int step = 1; step <= 20; ++step) {
        const auto candidate = mix(color, endpoint, step / 20.0);
        if (ratio(candidate) >= target) return candidate;
    }
    return endpoint;
}

int hexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

} // namespace

ThemeColors defaultColors(bool light)
{
    if (light) {
        return {{{{235, 235, 235, 255}, {45, 45, 45, 255}, {0, 167, 196, 255}}}};
    }
    return {{{{45, 45, 45, 255}, {245, 245, 245, 255}, {0, 217, 192, 255}}}};
}

void updateLegacyDefaultColors(ThemeColors& colors, bool light)
{
    const ThemeColors previous = light
        ? ThemeColors{{{{250, 249, 246, 255}, {38, 35, 31, 255}, {47, 105, 179, 255}}}}
        : ThemeColors{{{{27, 27, 29, 255}, {224, 224, 227, 255}, {108, 157, 231, 255}}}};
    const auto current = defaultColors(light);
    for (std::size_t i = 0; i < colors.values.size(); ++i) {
        const auto saved = colors.values[i];
        const auto old = previous.values[i];
        if (saved.r == old.r && saved.g == old.g && saved.b == old.b) colors.values[i] = current.values[i];
    }
}
ThemeColors presetColors(ThemeMode mode, bool systemLight)
{
    if (mode == ThemeMode::latte) return {{{{239, 241, 245, 255}, {76, 79, 105, 255}, {234, 118, 203, 255}}}};
    if (mode == ThemeMode::solarized) return {{{{253, 246, 227, 255}, {101, 123, 131, 255}, {133, 153, 0, 255}}}};
    if (mode == ThemeMode::gacki) return {{{{0xFC, 0xF2, 0xC7, 255}, {0x04, 0x09, 0x26, 255}, {0xEE, 0x3A, 0x5E, 255}}}};
    return defaultColors(mode == ThemeMode::light || (mode == ThemeMode::automatic && systemLight));
}

Palette makePalette(const ThemeColors& colors)
{
    const auto bg = colors[ThemeColor::background];
    const auto fg = colors[ThemeColor::text];
    const auto highlight = colors[ThemeColor::highlight];
    const auto surfaceInk = legible(fg, bg, bg, 4.5);
    const auto top = bg;
    const auto panel = mix(bg, surfaceInk, 0.045);
    const auto selection = mix(bg, highlight, 0.28);
    const auto shade = legible(fg, bg, selection, 4.5);
    const auto muted = legible(mix(shade, bg, 0.29), bg, panel, 4.5);
    const auto accent = highlight;
    return {
        bg, top, panel, mix(bg, surfaceInk, 0.18), mix(bg, surfaceInk, 0.10),
        mix(bg, surfaceInk, 0.17), fg, muted, accent, selection,
        legible(mix(highlight, shade, 0.30), bg, panel, 4.5),
        mix(bg, highlight, 0.13), legible(highlight, bg, selection, 3.0),
        legible(mix(fg, highlight, 0.20), bg, selection, 4.5)
    };
}

bool systemUsesLightTheme()
{
#ifdef _WIN32
    DWORD value = 0;
    DWORD size = sizeof(value);
    const auto status = RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status != ERROR_SUCCESS || value != 0;
#elif defined(__APPLE__)
    const auto value = CFPreferencesCopyValue(CFSTR("AppleInterfaceStyle"),
        kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    if (!value) return true;
    const bool dark = CFGetTypeID(value) == CFStringGetTypeID() &&
        CFStringCompare(static_cast<CFStringRef>(value), CFSTR("Dark"),
                       kCFCompareCaseInsensitive) == kCFCompareEqualTo;
    CFRelease(value);
    return !dark;
#else
    const auto* gtk = SDL_getenv("GTK_THEME");
    if (!gtk || !*gtk) return false;
    std::string theme(gtk);
    std::transform(theme.begin(), theme.end(), theme.begin(),
        [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return theme.find("dark") == std::string::npos;
#endif
}

std::string colorHex(SDL_Color color)
{
    constexpr auto* digits = "0123456789ABCDEF";
    std::string value = "#";
    for (const auto channel : {color.r, color.g, color.b}) {
        value += digits[channel >> 4];
        value += digits[channel & 15];
    }
    return value;
}

std::optional<SDL_Color> parseHexColor(std::string_view value)
{
    if (!value.empty() && value.front() == '#') value.remove_prefix(1);
    if (value.size() != 6) return {};
    std::array<Uint8, 3> rgb{};
    for (std::size_t i = 0; i < rgb.size(); ++i) {
        const int hi = hexDigit(value[i * 2]);
        const int lo = hexDigit(value[i * 2 + 1]);
        if (hi < 0 || lo < 0) return {};
        rgb[i] = static_cast<Uint8>(hi * 16 + lo);
    }
    return SDL_Color{rgb[0], rgb[1], rgb[2], 255};
}
