#include "editor_tab.hpp"
#include "onimd_reference.hpp"
#include "onimd_window_icon.hpp"
#include "theme.hpp"
#include "phosphor_icons.hpp"
#include "writing_dictionary.hpp"
#include "spelling_dictionary.hpp"

#include <SDL.h>
#include <SDL_ttf.h>

#ifdef __SWITCH__
#include "switch_keyboard.hpp"
#include "keyboard_taco/k380_address.h"
#include "setup.h"
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <memory>
#include <sstream>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <SDL_syswm.h>
#endif

namespace {

namespace fs = std::filesystem;
using Clock = SaveClock;
using HistoryClock = std::chrono::system_clock;
using namespace std::chrono_literals;

bool changesWindowGeometry(Uint8 event)
{
    return event == SDL_WINDOWEVENT_SIZE_CHANGED || event == SDL_WINDOWEVENT_DISPLAY_CHANGED ||
           event == SDL_WINDOWEVENT_MAXIMIZED || event == SDL_WINDOWEVENT_RESTORED;
}

#ifdef __SWITCH__
constexpr bool fullscreenAvailable = false;
#else
constexpr bool fullscreenAvailable = true;
#endif

constexpr int touchTarget = 48;
constexpr int topHeight = 64;
constexpr int rowHeight = 56;
constexpr int outlineRowHeight = 42;
constexpr int outlineFooterHeight = 36;
constexpr int inset = 24;
constexpr int writingRowHeight = 38;
constexpr int writingViewTop = topHeight + 86;
constexpr int writingListTop = writingViewTop + touchTarget + 4;
constexpr int writingFooterHeight = 52;
constexpr int writingFolderSize = 42;
constexpr int minZoom = 60;
constexpr int maxZoom = 400;
constexpr int zoomStep = 10;
constexpr auto maxZoomSteps = static_cast<float>((maxZoom - minZoom) / zoomStep);
constexpr int defaultZoom = 80;
#ifdef __SWITCH__
constexpr bool defaultLargerUi = true;
#else
constexpr bool defaultLargerUi = false;
#endif
constexpr int minEditorWidth = 320;
constexpr int maxEditorWidth = 2400;
constexpr int defaultEditorWidth = 960;

std::optional<int> parseEditorWidth(std::string_view value)
{
    int width = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, width);
    if (result.ec != std::errc{} || result.ptr != end || width < minEditorWidth || width > maxEditorWidth) return {};
    return width;
}
using WritingLanguage = WritingDictionary::Language;
constexpr std::array writingLanguageLabels{"All", "German", "English"};
constexpr std::array writingLanguages{WritingLanguage::all, WritingLanguage::german, WritingLanguage::english};
constexpr std::array writingLanguageKeys{"de", "en", "all"};
enum class WritingView { synonyms, translation, spelling };
constexpr std::array writingViewLabels{"Synonyms", "Translation", "Spelling"};
constexpr std::array writingViewKeys{"synonyms", "translation", "spelling"};
constexpr std::array writingViewIcons{PhosphorIcons::Icon::bookOpen, PhosphorIcons::Icon::translate,
                                      PhosphorIcons::Icon::sealCheck};
enum class Panel { files, outline, format, writing, search };
constexpr std::array sidebarPanelKeys{"files", "outline", "format", "writing"};
enum class Mode { edit, live };
enum class LinePresentation { edit, liveSource, preview };
enum class Action { sidebar, files, outline, format, writing, smaller, larger, mode, search, undo, redo, onigiri, settings };

enum class FormatScope { inlineText, linePrefix, fencedBlock, divider };

struct Format {
    const char* label;
    const char* opening;
    const char* closing;
    int style = TTF_STYLE_NORMAL;
    FormatScope scope = FormatScope::inlineText;
};

constexpr std::array formats{
    Format{"**Bold**", "**", "**", TTF_STYLE_BOLD},
    Format{"*Italic*", "*", "*", TTF_STYLE_ITALIC},
    Format{"~~Strikethrough~~", "~~", "~~", TTF_STYLE_STRIKETHROUGH},
    Format{"- List", "- ", "", TTF_STYLE_NORMAL, FormatScope::linePrefix},
    Format{"1. Numbered", "1. ", "", TTF_STYLE_NORMAL, FormatScope::linePrefix},
    Format{"- [ ] Task", "- [ ] ", "", TTF_STYLE_NORMAL, FormatScope::linePrefix},
    Format{"- [x] Done", "- [x] ", "", TTF_STYLE_STRIKETHROUGH, FormatScope::linePrefix},
    Format{"# Heading 1", "# ", "", TTF_STYLE_BOLD, FormatScope::linePrefix},
    Format{"## Heading 2", "## ", "", TTF_STYLE_BOLD, FormatScope::linePrefix},
    Format{"### Heading 3", "### ", "", TTF_STYLE_BOLD, FormatScope::linePrefix},
    Format{"#### Heading 4", "#### ", "", TTF_STYLE_BOLD, FormatScope::linePrefix},
    Format{"##### Heading 5", "##### ", "", TTF_STYLE_BOLD, FormatScope::linePrefix},
    Format{"###### Heading 6", "###### ", "", TTF_STYLE_BOLD, FormatScope::linePrefix},
    Format{"> Quote", "> ", "", TTF_STYLE_ITALIC, FormatScope::linePrefix},
    Format{"`Code`", "`", "`"},
    Format{"``` Code block ```", "```\n", "\n```", TTF_STYLE_NORMAL, FormatScope::fencedBlock},
    Format{"[Link](URL)", "[", "](URL)", TTF_STYLE_UNDERLINE},
    Format{"---", "\n---\n", "", TTF_STYLE_NORMAL, FormatScope::divider},
    Format{"==Highlight==", "==", "=="},
    Format{"[[Note link]]", "[[", "]]", TTF_STYLE_UNDERLINE},
    Format{"%%Comment%%", "%%", "%%"},
};

// Emoji and other symbols live outside the editor typeface. These system faces
// are opened one at a time, only once a character needs one. A build for a
// platform without a symbol font can ship "emoji.ttf" next to the other fonts.
const std::vector<std::string>& systemSymbolFonts()
{
    static const std::vector<std::string> paths = [] {
#ifdef _WIN32
        const auto* root = SDL_getenv("SystemRoot");
        const std::string windows = root && *root ? root : "C:\\Windows";
        return std::vector<std::string>{windows + "\\Fonts\\seguiemj.ttf", windows + "\\Fonts\\seguisym.ttf"};
#elif defined(__APPLE__)
        return std::vector<std::string>{"/System/Library/Fonts/Apple Color Emoji.ttc",
                                        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf"};
#else
        return std::vector<std::string>{"/usr/share/fonts/noto/NotoEmoji-Regular.ttf",
                                        "/usr/share/fonts/truetype/noto/NotoSansEmoji-Regular.ttf",
                                        "/usr/share/fonts/TTF/NotoEmoji-Regular.ttf",
                                        "/usr/share/fonts/truetype/freefont/FreeSans.ttf"};
#endif
    }();
    return paths;
}

std::size_t utf8SequenceLength(char first)
{
    const auto byte = static_cast<unsigned char>(first);
    if (byte < 0x80) return 1;
    if ((byte & 0xE0) == 0xC0) return 2;
    if ((byte & 0xF0) == 0xE0) return 3;
    if ((byte & 0xF8) == 0xF0) return 4;
    return 1;
}

std::uint32_t utf8Codepoint(std::string_view value, std::size_t offset)
{
    const auto length = utf8SequenceLength(value[offset]);
    if (length == 1) return static_cast<unsigned char>(value[offset]);
    std::uint32_t codepoint = static_cast<unsigned char>(value[offset]) & (0xFFu >> (length + 1));
    for (std::size_t index = 1; index < length && offset + index < value.size(); ++index) {
        codepoint = (codepoint << 6) | (static_cast<unsigned char>(value[offset + index]) & 0x3Fu);
    }
    return codepoint;
}

// Folds ASCII and Latin letters so a search finds either spelling, such as Ä and ä.
std::uint32_t foldCodepoint(std::uint32_t codepoint)
{
    if (codepoint >= 'A' && codepoint <= 'Z') return codepoint + ('a' - 'A');
    if (codepoint >= 0xC0 && codepoint <= 0xDE && codepoint != 0xD7) return codepoint + 0x20;
    const bool upperOfPair = (codepoint >= 0x100 && codepoint <= 0x137 && codepoint % 2 == 0) ||
        (codepoint >= 0x139 && codepoint <= 0x148 && codepoint % 2 != 0) ||
        (codepoint >= 0x14A && codepoint <= 0x177 && codepoint % 2 == 0);
    if (upperOfPair) return codepoint + 1;
    return codepoint == 0x178 ? 0xFF : codepoint;
}

// Lowercases text for searching. Every folded letter keeps the number of bytes it had,
// so a match found in the folded copy is still at the same offset in the document.
std::string foldCase(std::string_view value)
{
    std::string folded;
    folded.reserve(value.size());
    for (std::size_t offset = 0; offset < value.size(); offset += utf8SequenceLength(value[offset])) {
        const auto codepoint = utf8Codepoint(value, offset);
        const auto lower = foldCodepoint(codepoint);
        if (lower == codepoint) folded.append(value.substr(offset, utf8SequenceLength(value[offset])));
        else if (lower < 0x80) folded += static_cast<char>(lower);
        else {
            folded += static_cast<char>(0xC0 | (lower >> 6));
            folded += static_cast<char>(0x80 | (lower & 0x3F));
        }
    }
    return folded;
}

bool glyphProvided(TTF_Font* face, std::uint32_t codepoint)
{
    if (!face) return false;
#if SDL_TTF_VERSION_ATLEAST(2, 20, 0)
    return TTF_GlyphIsProvided32(face, static_cast<Uint32>(codepoint)) != 0;
#else
    return codepoint <= 0xFFFF && TTF_GlyphIsProvided(face, static_cast<Uint16>(codepoint)) != 0;
#endif
}

struct Canvas {
    using Font = std::unique_ptr<TTF_Font, decltype(&TTF_CloseFont)>;
    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    static constexpr int supersampling = 2;
    static constexpr int spellingWaveHeight = 6;

    explicit Canvas(SDL_Renderer* renderer, const fs::path& typeface,
                    float sizeScale = 1.f, float baselineScale = 0.f)
        : renderer(renderer), typeface(typeface.u8string()), sizeScale(sizeScale), baselineScale(baselineScale) {}

    SDL_Renderer* renderer;
    std::string typeface;
    float sizeScale;
    float baselineScale;
    std::map<std::pair<int, int>, Font> fonts;
    std::map<PhosphorIcons::Icon, Texture> icons;
    Texture spellingWaveTexture{nullptr, SDL_DestroyTexture};
    // Symbol faces stay closed until a character needs one, so a twelve megabyte
    // system emoji font never slows down startup.
    std::map<std::pair<int, int>, std::vector<Font>> symbolFaces;
    std::map<std::pair<int, int>, std::size_t> symbolTried;
    std::map<std::pair<int, int>, std::map<std::uint32_t, TTF_Font*>> glyphFaces;
    // Emoji a little smaller than the text sit inside the line padding.
    static constexpr float symbolScale = 0.9f;
    static constexpr float missingScale = 0.45f;

    TTF_Font* font(int size, int style = TTF_STYLE_NORMAL)
    {
        const auto key = std::make_pair(size, style);
        if (const auto found = fonts.find(key); found != fonts.end()) {
            return found->second.get();
        }
        const auto points = static_cast<int>(std::lround(size * supersampling * sizeScale));
        Font face(TTF_OpenFont(typeface.c_str(), points), TTF_CloseFont);
        if (face) {
            TTF_SetFontStyle(face.get(), style);
            TTF_SetFontHinting(face.get(), TTF_HINTING_LIGHT_SUBPIXEL);
        }
        return fonts.emplace(key, std::move(face)).first->second.get();
    }

    std::vector<std::string> symbolPaths() const
    {
        std::vector<std::string> paths;
        const auto folder = fs::u8path(typeface).parent_path();
        for (const auto* name : {"emoji.ttf", "NotoEmoji-Regular.ttf", "NotoColorEmoji.ttf"}) {
            paths.push_back((folder / name).u8string());
        }
        const auto& system = systemSymbolFonts();
        paths.insert(paths.end(), system.begin(), system.end());
        return paths;
    }

    // Opens fallback faces in order until one carries the character, and remembers
    // the answer for every code point, including the ones nothing can draw.
    TTF_Font* symbolFace(std::uint32_t codepoint, int size, int style)
    {
        const auto key = std::make_pair(size, style);
        auto& cache = glyphFaces[key];
        if (const auto known = cache.find(codepoint); known != cache.end()) return known->second;
        auto& faces = symbolFaces[key];
        auto& tried = symbolTried[key];
        TTF_Font* face = nullptr;
        for (auto& opened : faces) {
            if (!glyphProvided(opened.get(), codepoint)) continue;
            face = opened.get();
            break;
        }
        if (!face) {
            const auto paths = symbolPaths();
            const auto points = std::max(1, static_cast<int>(std::lround(size * supersampling * sizeScale * symbolScale)));
            while (!face && tried < paths.size()) {
                std::error_code error;
                if (!fs::exists(fs::u8path(paths[tried]), error)) {
                    ++tried;
                    continue;
                }
                Font opened(TTF_OpenFont(paths[tried++].c_str(), points), TTF_CloseFont);
                if (!opened) continue;
                TTF_SetFontStyle(opened.get(), style);
                TTF_SetFontHinting(opened.get(), TTF_HINTING_LIGHT_SUBPIXEL);
                auto* candidate = faces.emplace_back(std::move(opened)).get();
                if (glyphProvided(candidate, codepoint)) face = candidate;
            }
        }
        cache.emplace(codepoint, face);
        return face;
    }

    // Joiners, selectors and skin tone modifiers only describe the symbol before
    // them. No font draws them alone, so they stay invisible and cost no width.
    static bool ignorableSymbol(std::uint32_t codepoint)
    {
        return codepoint == 0x200D || codepoint == 0xFE0E || codepoint == 0xFE0F
            || (codepoint >= 0x1F3FB && codepoint <= 0x1F3FF);
    }

    struct Run { std::string_view text; TTF_Font* face; };

    bool needsSymbol(std::string_view value, TTF_Font* primary) const
    {
        for (std::size_t offset = 0; offset < value.size(); offset += utf8SequenceLength(value[offset])) {
            const auto codepoint = utf8Codepoint(value, offset);
            if (codepoint >= 0x80 && (ignorableSymbol(codepoint) || !glyphProvided(primary, codepoint))) return true;
        }
        return false;
    }

    std::vector<Run> runs(std::string_view value, int size, int style, TTF_Font* primary)
    {
        std::vector<Run> result;
        TTF_Font* face = primary;
        std::size_t begin = 0;
        for (std::size_t offset = 0; offset < value.size();) {
            const auto codepoint = utf8Codepoint(value, offset);
            const auto stop = offset + utf8SequenceLength(value[offset]);
            if (ignorableSymbol(codepoint)) {
                if (offset > begin) result.push_back({value.substr(begin, offset - begin), face});
                begin = stop;
                offset = stop;
                continue;
            }
            auto* current = codepoint < 0x80 || glyphProvided(primary, codepoint)
                ? primary : symbolFace(codepoint, size, style);
            if (current != face) {
                result.push_back({value.substr(begin, offset - begin), face});
                begin = offset;
                face = current;
            }
            offset = stop;
        }
        result.push_back({value.substr(begin), face});
        return result;
    }

    float glyphWidth(std::string_view value, TTF_Font* face) const
    {
        int result = 0;
        if (face) TTF_SizeUTF8(face, std::string(value).c_str(), &result, nullptr);
        return static_cast<float>(result) / supersampling;
    }

#ifdef __SWITCH__
    struct RenderedText {
        TTF_Font* face = nullptr;
        std::string text;
        std::uint32_t color = 0;
        Texture texture{nullptr, SDL_DestroyTexture};
        int width = 0;
        int height = 0;

        std::size_t bytes() const { return static_cast<std::size_t>(width) * height * 4; }
    };
    static constexpr std::size_t textCacheBudget = 12 * 1024 * 1024;
    std::vector<RenderedText> renderedText = std::vector<RenderedText>(256);
    std::size_t renderedTextBytes = 0;
    std::size_t nextTextEviction = 0;
#endif

    void clearTextures()
    {
        icons.clear();
        spellingWaveTexture.reset();
#ifdef __SWITCH__
        for (auto& entry : renderedText) entry = {};
        renderedTextBytes = 0;
        nextTextEviction = 0;
#endif
    }

    struct WidthEntry {
        std::string text;
        int size = 0;
        int style = 0;
        float width = 0;
    };
    // Bound the cache even when a document contains mostly unique text.
    std::vector<WidthEntry> widths = std::vector<WidthEntry>(4096);

    float width(std::string_view value, int size, int style = TTF_STYLE_NORMAL)
    {
        if (value.empty()) return 0;
#ifdef __SWITCH__
        constexpr std::size_t maxCachedWidthLength = 512;
#else
        constexpr std::size_t maxCachedWidthLength = 96;
#endif
        if (value.size() > maxCachedWidthLength) return measureWidth(value, size, style);
        const auto hash = std::hash<std::string_view>{}(value);
        auto& entry = widths[(hash ^ (static_cast<std::size_t>(size) * 131 + style)) % widths.size()];
        if (entry.size != size || entry.style != style || entry.text != value) {
            entry.text.assign(value);
            entry.size = size;
            entry.style = style;
            entry.width = measureWidth(value, size, style);
        }
        return entry.width;
    }

    float measureWidth(std::string_view value, int size, int style)
    {
        auto* primary = font(size, style);
        if (value.empty() || !primary) return 0;
        if (!needsSymbol(value, primary)) return glyphWidth(value, primary);
        float total = 0;
        for (const auto& run : runs(value, size, style, primary)) {
            total += run.face ? glyphWidth(run.text, run.face) : missingWidth(run.text, size);
        }
        return total;
    }

    float text(std::string_view value, float x, float y, int size, SDL_Color color,
               int style = TTF_STYLE_NORMAL)
    {
        auto* primary = font(size, style);
        if (value.empty() || !primary) return 0;
        const auto baseline = baselineScale > 0 ? y + baselineScale * size
            : y + static_cast<float>(TTF_FontAscent(primary)) / supersampling;
        float advance = 0;
        if (!needsSymbol(value, primary)) {
            advance = render(value, primary, x, baseline, color);
        } else {
            for (const auto& run : runs(value, size, style, primary)) {
                if (run.face) advance += render(run.text, run.face, x + advance, baseline, color);
                else advance += missingRender(run.text, x + advance, baseline, size, color);
            }
        }
        return advance;
    }

    float render(std::string_view value, TTF_Font* face, float x, float baseline, SDL_Color ink)
    {
        const auto draw = [&](SDL_Texture* texture, int width, int height) {
            const SDL_FRect target{x, baseline - static_cast<float>(TTF_FontAscent(face)) / supersampling,
                                   static_cast<float>(width) / supersampling,
                                   static_cast<float>(height) / supersampling};
            if (texture) SDL_RenderCopyF(renderer, texture, nullptr, &target);
            return target.w;
        };
#ifdef __SWITCH__
        const auto color = (std::uint32_t{ink.r} << 24) | (std::uint32_t{ink.g} << 16) |
                           (std::uint32_t{ink.b} << 8) | ink.a;
        const auto hash = std::hash<std::string_view>{}(value) ^ std::hash<TTF_Font*>{}(face) ^ color;
        auto& entry = renderedText[hash % renderedText.size()];
        if (entry.texture && entry.face == face && entry.color == color && entry.text == value) {
            return draw(entry.texture.get(), entry.width, entry.height);
        }
#endif
        Surface pixels(TTF_RenderUTF8_Blended(face, std::string(value).c_str(), ink), SDL_FreeSurface);
        if (!pixels) return 0;
        Texture texture(SDL_CreateTextureFromSurface(renderer, pixels.get()), SDL_DestroyTexture);
        if (texture) SDL_SetTextureScaleMode(texture.get(), SDL_ScaleModeLinear);
#ifdef __SWITCH__
        const auto bytes = static_cast<std::size_t>(pixels->w) * pixels->h * 4;
        if (texture && bytes <= textCacheBudget) {
            renderedTextBytes -= entry.bytes();
            entry = {};
            while (renderedTextBytes > textCacheBudget - bytes) {
                auto& evicted = renderedText[nextTextEviction];
                renderedTextBytes -= evicted.bytes();
                evicted = {};
                nextTextEviction = (nextTextEviction + 1) % renderedText.size();
            }
            entry = {face, std::string(value), color, std::move(texture), pixels->w, pixels->h};
            renderedTextBytes += bytes;
            return draw(entry.texture.get(), entry.width, entry.height);
        }
#endif
        return draw(texture.get(), pixels->w, pixels->h);
    }

    static std::string missingLabel(std::uint32_t codepoint)
    {
        char label[16];
        const auto length = std::snprintf(label, sizeof(label), "%X", codepoint);
        return length > 0 ? std::string(label, static_cast<std::size_t>(length)) : std::string{"?"};
    }

    int missingSize(int size) const { return std::max(9, static_cast<int>(std::lround(size * missingScale))); }

    // Nothing on this system draws the character, so show its code point in a box
    // instead of an empty gap the cursor appears to vanish into.
    float missingWidth(std::string_view value, int size)
    {
        auto* face = font(missingSize(size));
        float total = 0;
        for (std::size_t offset = 0; offset < value.size(); offset += utf8SequenceLength(value[offset])) {
            total += std::max(glyphWidth(missingLabel(utf8Codepoint(value, offset)), face) + 7.f, size * 0.62f);
        }
        return total;
    }

    float missingRender(std::string_view value, float x, float baseline, int size, SDL_Color ink)
    {
        const auto labelSize = missingSize(size);
        auto* face = font(labelSize);
        const auto height = std::max(10, static_cast<int>(std::lround(size * 0.66f)));
        float advance = 0;
        for (std::size_t offset = 0; offset < value.size(); offset += utf8SequenceLength(value[offset])) {
            const auto code = missingLabel(utf8Codepoint(value, offset));
            const auto codeWidth = glyphWidth(code, face);
            const auto span = std::max(codeWidth + 7.f, size * 0.62f);
            const SDL_Rect box{static_cast<int>(x + advance) + 1, static_cast<int>(baseline) - height,
                               static_cast<int>(span) - 2, height};
            color(ink);
            SDL_RenderDrawRect(renderer, &box);
            render(code, face, x + advance + (span - codeWidth) / 2.f,
                   baseline - static_cast<float>(height) * 0.22f, ink);
            advance += span;
        }
        return advance;
    }

    void icon(PhosphorIcons::Icon id, int x, int y, SDL_Color ink, int extent = 20)
    {
        auto found = icons.find(id);
        if (found == icons.end()) {
            constexpr auto size = PhosphorIcons::size;
            const auto mask = PhosphorIcons::masks[static_cast<std::size_t>(id)];
            std::array<Uint8, size * size * 4> pixels;
            auto current = pixels.begin();
            for (auto run = mask.begin; run != mask.end; ++run) {
                for (int count = *run >> 8; count > 0; --count) {
                    *current++ = 255;
                    *current++ = 255;
                    *current++ = 255;
                    *current++ = static_cast<Uint8>(*run);
                }
            }
            Texture texture(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                              size, size), SDL_DestroyTexture);
            if (!texture) return;
            SDL_UpdateTexture(texture.get(), nullptr, pixels.data(), size * 4);
            SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(texture.get(), SDL_ScaleModeLinear);
            found = icons.emplace(id, std::move(texture)).first;
        }
        const SDL_Rect target{x - extent / 2, y - extent / 2, extent, extent};
        SDL_SetTextureColorMod(found->second.get(), ink.r, ink.g, ink.b);
        SDL_RenderCopy(renderer, found->second.get(), nullptr, &target);
    }

    void spellingWave(int left, int right, int y)
    {
        if (right <= left) return;
        constexpr int tileWidth = 256;
        constexpr int textureWidth = tileWidth * supersampling;
        constexpr int textureHeight = spellingWaveHeight * supersampling;
        constexpr SDL_Color red{220, 57, 68, 255};

        if (!spellingWaveTexture) {
            Texture texture(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                              textureWidth, textureHeight), SDL_DestroyTexture);
            if (!texture) return;

            // Cache one antialiased strip of the sine wave for all misspellings.
            std::array<Uint8, textureWidth * textureHeight * 4> pixels;
            constexpr float phaseStep = 6.2831853f / 8;
            constexpr float amplitude = 1.6f;
            constexpr float strokeRadius = 0.75f;
            for (int x = 0; x < textureWidth; ++x) {
                const float phase = (x + 0.5f) * phaseStep / supersampling;
                const float center = spellingWaveHeight / 2.0f + amplitude * std::sin(phase);
                const float slope = amplitude * phaseStep * std::cos(phase);
                const float normal = std::sqrt(1.0f + slope * slope);
                for (int row = 0; row < textureHeight; ++row) {
                    const float distance = std::abs((row + 0.5f) / supersampling - center) / normal;
                    const float alpha = std::clamp(0.5f + (strokeRadius - distance) * supersampling, 0.0f, 1.0f);
                    const auto pixel = pixels.begin() + (row * textureWidth + x) * 4;
                    pixel[0] = red.r;
                    pixel[1] = red.g;
                    pixel[2] = red.b;
                    pixel[3] = static_cast<Uint8>(std::lround(alpha * 255));
                }
            }
            if (SDL_UpdateTexture(texture.get(), nullptr, pixels.data(), textureWidth * 4) != 0) return;
            SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(texture.get(), SDL_ScaleModeLinear);
            spellingWaveTexture = std::move(texture);
        }

        for (int x = left; x < right; x += tileWidth) {
            const int width = std::min(tileWidth, right - x);
            const SDL_Rect source{0, 0, width * supersampling, textureHeight};
            const SDL_Rect target{x, y, width, spellingWaveHeight};
            SDL_RenderCopy(renderer, spellingWaveTexture.get(), &source, &target);
        }
    }

    void color(SDL_Color value) { SDL_SetRenderDrawColor(renderer, value.r, value.g, value.b, value.a); }
    void fill(SDL_Rect rect, SDL_Color value)
    {
        color(value);
        SDL_RenderFillRect(renderer, &rect);
    }
};

std::string shortcutTooltip(std::string_view label, std::string_view keys, bool controlOnly = false)
{
    std::string tooltip(label);
    if (keys.empty()) return tooltip;
#if defined(__APPLE__)
    tooltip += controlOnly ? " · Ctrl+" : " · Cmd+";
#else
    (void)controlOnly;
    tooltip += " · Ctrl+";
#endif
    tooltip += keys;
    return tooltip;
}

struct ToolbarButton {
    Action action;
    const char* name;
    PhosphorIcons::Icon icon;
    std::string_view shortcut = {};
};

constexpr std::array toolbar{
    ToolbarButton{Action::sidebar, "Sidebar", PhosphorIcons::Icon::sidebar, "Q"},
    ToolbarButton{Action::files, "Files", PhosphorIcons::Icon::files, "W"},
    ToolbarButton{Action::outline, "Outline", PhosphorIcons::Icon::list, "E"},
    ToolbarButton{Action::format, "Formatting", PhosphorIcons::Icon::format, "R"},
    ToolbarButton{Action::writing, "Writing suggestions", PhosphorIcons::Icon::chatCentered, "T"},
    ToolbarButton{Action::search, "Find", PhosphorIcons::Icon::search, "F"},
    ToolbarButton{Action::mode, "Switch view", PhosphorIcons::Icon::edit},
    ToolbarButton{Action::smaller, "Zoom out", PhosphorIcons::Icon::minus, "Scroll down or Minus"},
    ToolbarButton{Action::larger, "Zoom in", PhosphorIcons::Icon::plus, "Scroll up or Plus"},
    ToolbarButton{Action::undo, "Undo", PhosphorIcons::Icon::undo, "Z"},
    ToolbarButton{Action::redo, "Redo", PhosphorIcons::Icon::redo, "Shift+Z"},
    ToolbarButton{Action::onigiri, "OniMD menu", PhosphorIcons::Icon::onigiri},
    ToolbarButton{Action::settings, "Settings", PhosphorIcons::Icon::settings},
};
constexpr std::size_t toolbarRightStart = 6;

struct WritingSuggestions {
    Document::Position begin = 0;
    Document::Position end = 0;
    bool canComplete = false;
    std::string word;
    std::string completion;
    std::optional<bool> spellingCorrect;
    std::vector<std::string> alternatives;
    std::size_t englishTranslations = 0;
    std::optional<std::size_t> highlighted;
};
struct Heading {
    std::size_t row;
    int level;
    std::string_view title;
};

int headingLevel(std::string_view line)
{
    const auto end = line.find_first_not_of('#');
    return end != std::string_view::npos && end >= 1 && end <= 6 && line[end] == ' '
        ? static_cast<int>(end) : 0;
}

std::size_t blockPrefixEnd(std::string_view line, int level, const std::optional<ListItem>& list)
{
    if (list) return list->body;
    if (!level && line.substr(0, 2) != "> ") return 0;
    const auto markerEnd = static_cast<std::size_t>(level ? level : 1);
    return std::min(line.size(), line.find_first_not_of(" \t", markerEnd));
}

bool utf8Continuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

enum class Tone { text, markup, accent };

struct Span {
    std::size_t begin;
    std::size_t end;
    std::string_view text;
    int style;
    Tone tone;
    bool source;
    float left;
    float width;
    std::string replacement{};
    bool highlighted = false;

    std::string_view visible() const { return source ? text : std::string_view(replacement); }
};

struct Checkbox {
    std::size_t span;
    float centerX;
    int size;
    bool checked;
};

struct Link {
    std::size_t begin, end;
    std::string_view target;
    bool web = false;
};

std::size_t webSchemeLength(std::string_view url)
{
    if (url.size() >= 8 && SDL_strncasecmp(url.data(), "https://", 8) == 0) return 8;
    if (url.size() >= 7 && SDL_strncasecmp(url.data(), "http://", 7) == 0) return 7;
    return 0;
}

std::size_t webUrlEnd(std::string_view line, std::size_t start)
{
    int parentheses = 0;
    auto end = start;
    for (; end < line.size(); ++end) {
        const auto ch = static_cast<unsigned char>(line[end]);
        if (std::isspace(ch) || std::iscntrl(ch) || ch == '<' || ch == '>' || ch == '"' || ch == '`') break;
        if (ch == '(') ++parentheses;
        if (ch == ')') {
            if (parentheses == 0) break;
            --parentheses;
        }
    }
    return end;
}

struct WebDestination {
    std::string_view url;
    std::size_t closing;
};

std::optional<WebDestination> markdownWebDestination(std::string_view line, std::size_t start)
{
    start = line.find_first_not_of(" \t", start);
    if (start == std::string_view::npos) return {};
    const bool angled = line[start] == '<';
    if (angled) ++start;
    const auto scheme = webSchemeLength(line.substr(start));
    if (!scheme) return {};
    const auto end = webUrlEnd(line, start + scheme);
    if (end == start + scheme || (angled && (end == line.size() || line[end] != '>'))) return {};

    const auto afterUrl = end + angled;
    auto closing = line.find_first_not_of(" \t", afterUrl);
    if (closing != std::string_view::npos && closing > afterUrl) {
        const auto delimiter = line[closing];
        if (delimiter == '"' || delimiter == '\'' || delimiter == '(') {
            const auto titleEnd = line.find(delimiter == '(' ? ')' : delimiter, closing + 1);
            if (titleEnd == std::string_view::npos) return {};
            closing = line.find_first_not_of(" \t", titleEnd + 1);
        }
    }
    if (closing == std::string_view::npos || line[closing] != ')') return {};
    return WebDestination{line.substr(start, end - start), closing};
}

using TextRanges = std::vector<std::pair<std::size_t, std::size_t>>;

struct LineLayout {
    Canvas& canvas;
    std::string_view source;
    int size;
    std::vector<Span> spans;
    float width = 0;
    bool rule = false;
    bool quote = false;
    std::optional<Checkbox> checkbox;
    std::vector<Link> links;
    std::size_t begin = 0;
    std::size_t end = source.size();
    float continuationIndent = 0;
    TextRanges spellingExcluded{};

    void add(std::size_t begin, std::size_t end, int style, Tone tone = Tone::text, bool highlighted = false)
    {
        while (begin < end) {
            // Keep each rasterized run within the renderer's texture size limit.
            auto stop = std::min(end, begin + 96);
            while (stop > begin + 1 && stop < end && utf8Continuation(source[stop])) --stop;
            const auto part = source.substr(begin, stop - begin);
            const auto length = canvas.width(part, size, style);
            spans.push_back({begin, stop, part, style, tone, true, width, length, {}, highlighted});
            width += length;
            begin = stop;
        }
    }

    void substitute(std::size_t begin, std::size_t end, std::string_view label, int style)
    {
        const auto length = canvas.width(label, size, style);
        spans.push_back({begin, end, {}, style, Tone::accent, false, width, length, std::string(label)});
        width += length;
    }

    void gap(std::size_t begin, std::size_t end, float length)
    {
        spans.push_back({begin, end, {}, TTF_STYLE_NORMAL, Tone::accent, false, width, length});
        width += length;
    }
    float pixel(std::size_t offset) const
    {
        for (const auto& span : spans) {
            if (offset <= span.begin) return span.left;
            if (offset < span.end && span.source) {
                return span.left + canvas.width(span.text.substr(0, offset - span.begin), size, span.style);
            }
            if (offset < span.end) return span.left;
        }
        return width;
    }

    std::size_t position(float target) const
    {
        for (const auto& span : spans) {
            if (target >= span.left + span.width) continue;
            if (!span.source) {
                return target < span.left + span.width / 2 ? span.begin : span.end;
            }
            // Find the closest UTF-8 boundary using the same advances as drawing.
            std::size_t left = 0;
            auto right = span.text.size();
            while (right - left > 1) {
                auto middle = left + (right - left) / 2;
                while (middle > left && utf8Continuation(span.text[middle])) --middle;
                if (middle == left) {
                    middle = left + 1;
                    while (middle < right && utf8Continuation(span.text[middle])) ++middle;
                    if (middle == right) break;
                }
                if (span.left + canvas.width(span.text.substr(0, middle), size, span.style) <= target) {
                    left = middle;
                } else {
                    right = middle;
                }
            }
            const auto a = span.left + canvas.width(span.text.substr(0, left), size, span.style);
            const auto b = span.left + canvas.width(span.text.substr(0, right), size, span.style);
            return span.begin + (target < (a + b) / 2 ? left : right);
        }
        return end;
    }
};

void layoutInline(LineLayout& layout, const TextRanges& comments, std::size_t begin, std::size_t limit,
                  int base, LinePresentation presentation, std::optional<std::size_t> caret,
                  bool highlight = false, int nesting = 0)
{
    const auto line = layout.source.substr(0, limit);
    const bool source = presentation != LinePresentation::preview;
    constexpr std::array markers{
        std::pair<std::string_view, int>{"***", TTF_STYLE_BOLD | TTF_STYLE_ITALIC},
        std::pair<std::string_view, int>{"___", TTF_STYLE_BOLD | TTF_STYLE_ITALIC},
        std::pair<std::string_view, int>{"**", TTF_STYLE_BOLD},
        std::pair<std::string_view, int>{"__", TTF_STYLE_BOLD},
        std::pair<std::string_view, int>{"~~", TTF_STYLE_STRIKETHROUGH},
        std::pair<std::string_view, int>{"==", TTF_STYLE_NORMAL},
        std::pair<std::string_view, int>{"*", TTF_STYLE_ITALIC},
        std::pair<std::string_view, int>{"_", TTF_STYLE_ITALIC},
    };
    auto plain = begin;
    const auto addPlain = [&](std::size_t end) {
        layout.add(plain, end, base, Tone::text, highlight);
    };
    const auto editingRange = [&](std::size_t start, std::size_t end) {
        if (!source) return false;
        if (presentation == LinePresentation::edit || !caret || (*caret >= start && *caret <= end)) return true;
        const auto gapStart = *caret < start ? *caret : end;
        const auto gapEnd = *caret < start ? start : *caret;
        return layout.source.find_first_not_of(" \t", gapStart) >= gapEnd;
    };
    const auto isPunctuation = [](char ch) { return std::ispunct(static_cast<unsigned char>(ch)); };
    const auto isSpace = [](char ch) { return std::isspace(static_cast<unsigned char>(ch)); };
    auto comment = comments.begin();
    for (auto i = begin; i < limit; ++i) {
        while (comment != comments.end() && comment->second <= i) ++comment;
        if (comment != comments.end() && comment->first <= i) {
            addPlain(i);
            plain = std::min(limit, comment->second);
            if (editingRange(comment->first, plain)) layout.add(i, plain, base, Tone::markup);
            i = plain - 1;
            continue;
        }
        if (line[i] == '\\' && i + 1 < limit && isPunctuation(line[i + 1])) {
            addPlain(i);
            if (source) layout.add(i, i + 1, base, Tone::markup);
            plain = ++i;
            continue;
        }
        if (line.substr(i, 2) == "[[" && (i == 0 || line[i - 1] != '!')) {
            const auto body = i + 2;
            const auto end = line.find("]]", body);
            if (end != std::string_view::npos && end > body && line.find('[', body) >= end) {
                const auto pipe = std::min(end, line.find('|', body));
                if (pipe > body) {
                    const auto label = pipe + 1 < end ? pipe + 1 : body;
                    const auto labelEnd = label == body ? pipe : end;
                    layout.spellingExcluded.emplace_back(i, label);
                    layout.spellingExcluded.emplace_back(labelEnd, end + 2);
                    addPlain(i);
                    const bool showMarkers = editingRange(i, end + 2);
                    if (showMarkers) layout.add(i, label, base, Tone::accent);
                    layout.add(label, labelEnd, base | TTF_STYLE_UNDERLINE, Tone::accent, highlight);
                    if (showMarkers) layout.add(labelEnd, end + 2, base, Tone::accent);
                    if (!source) layout.links.push_back({label, labelEnd, line.substr(body, pipe - body)});
                    plain = end + 2;
                    i = plain - 1;
                    continue;
                }
            }
            if (source) {
                addPlain(i);
                plain = end == body ? end + 2 : body;
                layout.add(i, plain, base, Tone::accent);
                i = plain - 1;
                continue;
            }
        }
        if (line[i] == '[' && (i == 0 || line[i - 1] != '[') && line.substr(i, 2) != "[[") {
            const auto middle = line.find("](", i + 1);
            if (middle != std::string_view::npos && line.find(']', i + 1) == middle && line.find('[', i + 1) >= middle) {
                const auto destination = middle + 2;
                const auto web = markdownWebDestination(line, destination);
                const auto end = web ? web->closing : line.find(')', destination);
                const bool complete = end != std::string_view::npos && middle > i + 1;
                if (source || complete) {
                    addPlain(i);
                    const bool showMarkers = complete ? editingRange(i, end + 1) : source;
                    if (showMarkers) layout.add(i, i + 1, base, Tone::accent);
                    layout.add(i + 1, middle, base | TTF_STYLE_UNDERLINE, Tone::accent, highlight);
                    plain = end == std::string_view::npos ? limit : end + 1;
                    layout.spellingExcluded.emplace_back(middle, plain);
                    if (complete && web) {
                        layout.links.push_back({i + 1, plain, web->url, true});
                    }
                    if (showMarkers) layout.add(middle, plain, base, Tone::accent);
                    i = plain - 1;
                    continue;
                }
            }
        }
        if (line[i] == '`') {
            const auto body = std::min(limit, line.find_first_not_of('`', i));
            const auto token = line.substr(i, body - i);
            auto end = line.find(token, body);
            while (end != std::string_view::npos &&
                   (line[end - 1] == '`' || (end + token.size() < limit && line[end + token.size()] == '`'))) {
                end = line.find(token, end + token.size());
            }
            if (end != std::string_view::npos) {
                layout.spellingExcluded.emplace_back(i, end + token.size());
                addPlain(i);
                const bool showMarkers = editingRange(i, end + token.size());
                if (showMarkers) layout.add(i, body, base, Tone::markup);
                layout.add(body, end, base, Tone::accent, highlight);
                if (showMarkers) layout.add(end, end + token.size(), base, Tone::markup);
                plain = end + token.size();
                i = plain - 1;
            } else {
                i = body - 1;
            }
            continue;
        }
        if ((line[i] == 'h' || line[i] == 'H') &&
            (i == begin || (!std::isalnum(static_cast<unsigned char>(line[i - 1])) && line[i - 1] != '_'))) {
            if (const auto scheme = webSchemeLength(line.substr(i))) {
                auto end = webUrlEnd(line, i + scheme);
                const bool angled = i > begin && line[i - 1] == '<' && end < limit && line[end] == '>';
                if (!angled) {
                    end = line.find_last_not_of(".,;:!?", end - 1) + 1;
                }
                if (end > i + scheme) {
                    addPlain(i);
                    layout.add(i, end, base | TTF_STYLE_UNDERLINE, Tone::accent, highlight);
                    layout.spellingExcluded.emplace_back(i, end);
                    layout.links.push_back({i, end, line.substr(i, end - i), true});
                    plain = end;
                    i = end - 1;
                    continue;
                }
            }
        }
        if (nesting >= 8) continue;
        for (const auto& [token, format] : markers) {
            if (line.substr(i, token.size()) != token) continue;
            if (i > begin && line[i - 1] == token.front()) continue;
            if (token.front() == '_' && i > begin && std::isalnum(static_cast<unsigned char>(line[i - 1]))) continue;
            const auto body = i + token.size();
            if (body >= limit || isSpace(line[body]) || line[body] == token.front()) continue;
            auto end = line.find(token, body);
            while (end != std::string_view::npos && (end == body || isSpace(line[end - 1]) ||
                   line[end - 1] == '\\' || (token.front() == '_' && end + token.size() < limit &&
                   std::isalnum(static_cast<unsigned char>(line[end + token.size()]))))) {
                end = line.find(token, end + token.size());
            }
            if (end == std::string_view::npos && (presentation != LinePresentation::liveSource ||
                (i != begin && !isSpace(line[i - 1])))) continue;
            const auto contentEnd = std::min(limit, end);
            const auto markerEnd = end == std::string_view::npos ? limit : end + token.size();
            const bool showMarkers = end == std::string_view::npos ? source : editingRange(i, markerEnd);
            addPlain(i);
            if (showMarkers) layout.add(i, body, base, Tone::markup);
            layoutInline(layout, comments, body, contentEnd, base | format, presentation, caret,
                         highlight || token == "==", nesting + 1);
            plain = markerEnd;
            if (showMarkers) {
                layout.add(contentEnd, plain, base, Tone::markup);
            }
            i = plain - 1;
            break;
        }
    }
    addPlain(limit);
}

LineLayout layoutLine(Canvas& canvas, std::string_view line, int size, LinePresentation presentation, bool code,
                      bool fence, const std::optional<ListItem>& list, const TextRanges& comments,
                      std::optional<std::size_t> caret, bool boldHeadings)
{
    LineLayout layout{canvas, line, size, {}, 0, false, false, {}, {}};
    const bool edit = presentation == LinePresentation::edit;
    if (code) {
        if (!fence || presentation != LinePresentation::preview) {
            layout.add(0, line.size(), TTF_STYLE_NORMAL, edit && fence ? Tone::markup : Tone::accent);
        }
        return layout;
    }
    if (isHorizontalRule(line)) {
        layout.rule = presentation != LinePresentation::liveSource;
        if (presentation != LinePresentation::preview) layout.add(0, line.size(), TTF_STYLE_NORMAL, Tone::markup);
        return layout;
    }

    const bool startsInComment = !comments.empty() && comments.front().first == 0;
    const int level = startsInComment ? 0 : headingLevel(line);
    int base = level && boldHeadings ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL;
    const auto prefix = startsInComment ? 0 : blockPrefixEnd(line, level, list);
    const bool showBlockPrefix = edit || (caret && *caret < prefix);
    if (showBlockPrefix) layout.add(0, prefix, TTF_STYLE_NORMAL, Tone::markup);
    if (list) {
        if (!showBlockPrefix) {
            layout.gap(0, list->marker, static_cast<float>(list->depth * (size + 6)));
            if (!list->checkbox || list->ordered()) {
                const auto marker = liveListMarker(*list);
                const auto afterMarker = list->checkbox ? *list->checkbox - 1 : prefix;
                const auto spacing = canvas.width(marker + "  ", size, base) - canvas.width(marker, size, base);
                layout.substitute(list->marker, list->markerEnd, marker, base);
                layout.gap(list->markerEnd, afterMarker, spacing);
            }
            if (list->checkbox) {
                const int iconSize = std::max(16, size);
                const int checkboxWidth = std::max(touchTarget, iconSize + 11);
                layout.checkbox = Checkbox{layout.spans.size(), layout.width + checkboxWidth / 2.0f,
                                           iconSize, list->checked};
                layout.gap(list->ordered() ? *list->checkbox - 1 : list->marker, prefix,
                           static_cast<float>(checkboxWidth));
            }
        }
        layout.continuationIndent = layout.width;
        if (list->checked) base |= TTF_STYLE_STRIKETHROUGH;
    } else if (level) {
        if (!showBlockPrefix) layout.gap(0, prefix, 0);
    } else if (prefix) {
        base |= TTF_STYLE_ITALIC;
        layout.quote = !showBlockPrefix;
        if (layout.quote) layout.gap(0, prefix, static_cast<float>(std::max(12, size / 2 + 5)));
        layout.continuationIndent = layout.width;
    }
    layoutInline(layout, comments, prefix, line.size(), base, presentation, caret);
    return layout;
}

struct WrappedLine {
    std::vector<LineLayout> rows;
    std::vector<Link> links;
    TextRanges spellingExcluded;
    int firstHeight;
    int rowHeight;

    int height() const { return firstHeight + static_cast<int>(rows.size() - 1) * rowHeight; }
    int top(std::size_t row) const { return row == 0 ? 0 : firstHeight + static_cast<int>(row - 1) * rowHeight; }
    int height(std::size_t row) const { return row == 0 ? firstHeight : rowHeight; }

    std::size_t rowAt(int y) const
    {
        if (y < firstHeight) return 0;
        return std::min(rows.size() - 1, static_cast<std::size_t>(1 + (y - firstHeight) / rowHeight));
    }

    std::size_t caretRow(std::size_t offset, bool atWrapEnd) const
    {
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const LineLayout& visual) {
            return offset < visual.end || (atWrapEnd && offset == visual.end);
        });
        return row == rows.end() ? rows.size() - 1 : static_cast<std::size_t>(row - rows.begin());
    }
};

struct SpanPosition {
    std::size_t index;
    std::size_t offset = 0;

    bool operator==(const SpanPosition& other) const { return index == other.index && offset == other.offset; }
};

WrappedLine wrapLine(LineLayout line, float width, int firstHeight, int rowHeight)
{
    WrappedLine result{{}, std::move(line.links), std::move(line.spellingExcluded), firstHeight, rowHeight};
    if (line.width <= width || line.spans.empty()) {
        result.rows.push_back(std::move(line));
        return result;
    }

    const auto measure = [&](const Span& span, std::size_t begin, std::size_t end) {
        if (begin == 0 && end == span.text.size()) return span.width;
        return line.canvas.width(span.text.substr(begin, end - begin), line.size, span.style);
    };
    const float continuationIndent = std::min(line.continuationIndent, width / 2);

    // Break over the whole styled line so a change of style cannot split a word.
    const SpanPosition end{line.spans.size()};
    SpanPosition start{0};
    std::size_t sourceStart = 0;
    while (!(start == end)) {
        const float indent = result.rows.empty() ? 0 : continuationIndent;
        float remaining = width - indent;
        auto fit = start;
        auto wordBreak = start;
        while (!(fit == end)) {
            const auto& span = line.spans[fit.index];
            const auto begin = fit.offset;
            auto stop = span.text.size();
            if (measure(span, begin, stop) > remaining) {
                if (!span.source && !(fit == start)) break;
                stop = begin;
                if (span.source) {
                    while (stop < span.text.size()) {
                        const auto next = std::min(span.text.size(), stop + utf8SequenceLength(span.text[stop]));
                        if (measure(span, begin, next) > remaining && (stop != begin || !(fit == start))) break;
                        stop = next;
                    }
                    if (stop == begin) break;
                }
            }
            const auto next = stop == span.text.size() ? SpanPosition{fit.index + 1}
                                                       : SpanPosition{fit.index, stop};
            if (span.source && stop > begin) {
                const auto space = span.text.substr(begin, stop - begin).find_last_of(" \t");
                if (space != std::string_view::npos) {
                    const auto afterSpace = begin + space + 1;
                    wordBreak = afterSpace == span.text.size() ? SpanPosition{fit.index + 1}
                                                               : SpanPosition{fit.index, afterSpace};
                }
            }
            remaining -= measure(span, begin, stop);
            fit = next;
            if (stop < span.text.size()) break;
        }
        const auto split = fit == end || wordBreak == start ? fit : wordBreak;
        auto& row = result.rows.emplace_back(LineLayout{line.canvas, line.source, line.size, {}, indent, false,
                                                      line.quote, {}, {}, sourceStart, sourceStart});
        for (auto position = start; !(position == split);) {
            const auto& span = line.spans[position.index];
            const auto stop = position.index == split.index ? split.offset : span.text.size();
            if (line.checkbox && position.index == line.checkbox->span) {
                row.checkbox = *line.checkbox;
                row.checkbox->centerX += row.width - span.left;
            }
            if (span.source) {
                const auto length = measure(span, position.offset, stop);
                const auto begin = span.begin + position.offset;
                row.end = span.begin + stop;
                row.spans.push_back({begin, row.end, span.text.substr(position.offset, stop - position.offset),
                                     span.style, span.tone, true, row.width, length, {}, span.highlighted});
                row.width += length;
            } else {
                row.spans.push_back(span);
                row.spans.back().left = row.width;
                row.width += span.width;
                row.end = span.end;
            }
            position = stop == span.text.size() ? SpanPosition{position.index + 1}
                                                : SpanPosition{position.index, stop};
        }
        if (split == end) {
            row.end = line.source.size();
            row.rule = line.rule;
        }
        sourceStart = row.end;
        start = split;
    }
    return result;
}

std::string_view trimRight(std::string_view value)
{
    const auto end = value.find_last_not_of(" \t");
    return end == std::string_view::npos ? std::string_view{} : value.substr(0, end + 1);
}

fs::path brandedDirectory(const fs::path& parent, const fs::path& child = {})
{
    // Keep using existing data in place, including the paths recorded in draft history.
    const auto legacy = parent / "TacoMD";
    std::error_code error;
    if (fs::is_directory(child.empty() ? legacy : legacy / child, error)) return legacy;
    return parent / "OniMD";
}

fs::path preferenceDirectory(const char* application, const char* legacyApplication)
{
#ifdef __SWITCH__
    (void)application;
    (void)legacyApplication;
    return "sdmc:/switch/OniMD";
#else
    const std::unique_ptr<char, decltype(&SDL_free)> legacy(
        SDL_GetPrefPath("TacoMD", legacyApplication), SDL_free);
    std::error_code error;
    if (legacy) {
        const auto directory = fs::u8path(legacy.get());
        if (!fs::is_empty(directory, error) && !error) return directory;
    }
    const std::unique_ptr<char, decltype(&SDL_free)> current(
        SDL_GetPrefPath("OniMD", application), SDL_free);
    return current ? fs::u8path(current.get()) : fs::path{};
#endif
}

fs::path defaultDirectory()
{
    for (const char* name : {"ONIMD_DOCUMENTS", "TACOMD_DOCUMENTS"}) {
        if (const char* chosen = SDL_getenv(name); chosen && *chosen) return fs::u8path(chosen);
    }
#ifdef __SWITCH__
    return "sdmc:/switch/OniMD/documents";
#elif defined(_WIN32)
    if (const wchar_t* home = _wgetenv(L"USERPROFILE")) {
        return brandedDirectory(fs::path(home) / "Documents");
    }
#else
    if (const char* home = SDL_getenv("HOME")) {
        return brandedDirectory(fs::u8path(home) / "Documents");
    }
#endif
    const auto fallback = preferenceDirectory("Documents", "Documents");
    return fallback.empty() ? fs::path("OniMD") : fallback;
}

bool absolutePath(const fs::path& path)
{
#ifdef __SWITCH__
    const auto name = path.generic_u8string();
    if (name.compare(0, 6, "sdmc:/") == 0 || name.compare(0, 7, "romfs:/") == 0) return true;
#endif
    return path.is_absolute();
}

fs::path canonicalPath(const fs::path& path)
{
#ifdef __SWITCH__
    if (absolutePath(path)) return path.lexically_normal();
#endif
    std::error_code error;
    auto canonical = fs::weakly_canonical(path, error);
    return error ? path.lexically_normal() : canonical;
}

bool samePath(const fs::path& left, const fs::path& right)
{
    if (left.empty() || right.empty()) return false;
#ifdef _WIN32
    return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
    return left == right;
#endif
}

fs::path bundledFolder(const char* name)
{
#ifdef __SWITCH__
    return fs::path("romfs:/") / name;
#else
    std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
    return base ? fs::u8path(base.get()) / name : fs::path(name);
#endif
}

fs::path bundledDictionaryFolder()
{
    return bundledFolder("dictionaries");
}

fs::path systemFontPath()
{
#ifdef _WIN32
    if (const auto* root = _wgetenv(L"WINDIR")) return fs::path(root) / "Fonts" / "segoeui.ttf";
    return {};
#elif defined(__APPLE__)
    return "/System/Library/Fonts/Supplemental/Arial.ttf";
#else
    return "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
#endif
}

struct EditorFont {
    const char* label;
    const char* key;
    const char* filename;
    float sizeScale = 1.f;
    float baselineScale = 1.03f;
    float lineScale = 0.f;
};

// Keep the editor's existing sizes and match the visible lowercase height.
// Playwrite needs extra line space at larger sizes for its accents and descenders.
constexpr EditorFont interfaceFont{"Noto Sans", "noto_sans", "NotoSans-Regular.ttf", 1.f, 0.f};
constexpr std::array editorFonts{
    EditorFont{"Inter", "inter", "Inter-Variable.ttf"},
    interfaceFont,
    EditorFont{"Roboto Mono", "roboto_mono", "RobotoMono-Regular.ttf"},
    EditorFont{"IBM Plex Sans", "ibm_plex_sans", "IBMPlexSans-Regular.ttf"},
    EditorFont{"Roboto", "roboto", "Roboto-Regular.ttf"},
    EditorFont{"Playwrite England Joined", "playwrite_england_joined", "PlaywriteGBJ.ttf", 0.96f, 1.10f, 1.50f},
    EditorFont{"ABeeZee", "abeezee", "ABeeZee-Regular.ttf"},
    EditorFont{"Neuton", "neuton", "Neuton-Regular.ttf", 1.18f},
};

constexpr std::size_t bundledFontCount = editorFonts.size();

struct CustomEditorFont {
    std::string key;
    std::string label;
    fs::path file;
};

bool isEditorFontFile(const fs::path& path)
{
    auto extension = path.extension().u8string();
    for (auto& ch : extension) ch = static_cast<char>(SDL_tolower(static_cast<unsigned char>(ch)));
    return extension == ".ttf" || extension == ".otf";
}

fs::path settingsPath()
{
#ifdef _WIN32
    if (const auto* appData = _wgetenv(L"APPDATA")) return brandedDirectory(fs::path(appData)) / "settings.ini";
#else
    if (const char* config = SDL_getenv("XDG_CONFIG_HOME")) return brandedDirectory(fs::u8path(config)) / "settings.ini";
    if (const char* home = SDL_getenv("HOME")) return brandedDirectory(fs::u8path(home) / ".config") / "settings.ini";
#endif
    const auto directory = preferenceDirectory("OniMD", "TacoMD");
    return directory.empty() ? fs::path{} : directory / "settings.ini";
}

fs::path customFontsDirectory()
{
    const auto settings = settingsPath();
    return settings.empty() ? fs::path{} : settings.parent_path() / "fonts";
}

bool openFontDirectory(const fs::path& directory)
{
#ifdef _WIN32
    return reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
#else
    constexpr char hex[] = "0123456789ABCDEF";
    std::string url = "file://";
    for (const unsigned char ch : directory.generic_u8string()) {
        if (SDL_isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            url += static_cast<char>(ch);
        } else {
            url += '%';
            url += hex[ch >> 4];
            url += hex[ch & 15];
        }
    }
    return SDL_OpenURL(url.c_str()) == 0;
#endif
}

fs::path historyPath()
{
    const auto settings = settingsPath();
    return settings.empty() ? fs::path{} : settings.parent_path() / "file-history.txt";
}

fs::path lastSaveDirectoryPath()
{
    const auto settings = settingsPath();
    return settings.empty() ? fs::path{} : settings.parent_path() / "last-save-directory.txt";
}

fs::path temporaryDirectory()
{
#ifdef _WIN32
    if (const auto* local = _wgetenv(L"LOCALAPPDATA"); local && *local) {
        return brandedDirectory(canonicalPath(fs::path(local)), "Temporary") / "Temporary";
    }
#endif
    const auto settings = settingsPath();
    return settings.empty() ? fs::path{} : canonicalPath(settings.parent_path()) / "Temporary";
}

bool isTemporaryDraftPath(const fs::path& file, const fs::path& root)
{
    if (root.empty() || !samePath(file.filename(), "draft.md") ||
        !samePath(file.parent_path().parent_path(), root)) return false;
    const auto folder = file.parent_path().filename().u8string();
    return folder.size() > 6 && folder.compare(0, 6, "draft-") == 0 &&
           folder.find_first_not_of("0123456789-", 6) == std::string::npos;
}

bool insideTemporaryDirectory(fs::path file, const fs::path& root)
{
    if (root.empty()) return false;
    while (!file.empty()) {
        if (samePath(file, root)) return true;
        const auto parent = file.parent_path();
        if (parent == file) break;
        file = parent;
    }
    return false;
}

std::int64_t historyTime(HistoryClock::time_point now = HistoryClock::now())
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
}

struct HistoryEntry {
    fs::path file;
    bool visible;
    std::string temporaryName{};
    std::int64_t removeAfter = 0;
};

struct FileRow {
    fs::path file;
    std::optional<std::size_t> tab;

    bool refersTo(const FileRow& other) const
    {
        return tab ? tab == other.tab : !other.tab && samePath(file, other.file);
    }
};

struct InlineRename {
    FileRow row;
    bool inTitle = false;
    Document field;
    Clock::time_point edited = Clock::now();
};

constexpr int fileListTop = topHeight + 10 + rowHeight;
constexpr int newDocumentRowHeight = touchTarget;
constexpr int fileListBottomMargin = 12;
constexpr std::size_t clearHistoryButton = 3;
constexpr int searchListTop = topHeight + 91;
constexpr int searchRowHeight = 66;

constexpr int settingsRowTop = touchTarget + 4;
constexpr std::size_t onigiriToolbarIndex = toolbar.size() - 2;

enum class SettingsPage { root, theme, editor, files, onigiri };
enum SettingsRow : std::size_t {
    themeCategory, editorCategory, filesCategory,
    themeSetting, colorSettings, resetColorsSetting = colorSettings + 3,
    fontSetting, headingWeightSetting, editorWidthSetting, uiScaleSetting, scrollbarSetting, minimalTopBarSetting, countsSetting,
    autosaveSetting, filesSetting, fileDialogSetting,
    welcomeSetting,
#ifdef __SWITCH__
    keyboardSetting, hbmenuFavoritesSetting,
#endif
    focusSetting, fullscreenSetting, shortcutsSetting, creditsSetting, versionSetting, resetDefaultsSetting, settingsRowCount
};

struct SettingsPageLayout {
    const char* title;
    SettingsRow first;
    SettingsRow end;
};

constexpr std::array settingsPages{
    SettingsPageLayout{"Settings", themeCategory, themeSetting},
    SettingsPageLayout{"Theme", themeSetting, fontSetting},
    SettingsPageLayout{"Editor", fontSetting, autosaveSetting},
    SettingsPageLayout{"Files & recovery", autosaveSetting, welcomeSetting},
    SettingsPageLayout{"OniMD", welcomeSetting, settingsRowCount}
};

enum class ScrollArea { none, sidebar, editor, settings };
enum class TouchPhase { pending, scrolling, selecting, scrollbar, handled };

struct TouchGesture {
    SDL_TouchID device;
    SDL_FingerID finger;
    SDL_Point start;
    SDL_Point last;
    Clock::time_point pressedAt;
    ScrollArea area;
    bool canSelect;
    TouchPhase phase = TouchPhase::pending;
};

constexpr auto touchHold = 450ms;
constexpr auto doubleTapInterval = 350ms;
constexpr int touchSlop = 8;
constexpr int doubleTapSlop = 20;

int touchDistance(SDL_Point a, SDL_Point b)
{
    return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

struct TouchTaps {
    struct Tap {
        SDL_Point point;
        Clock::time_point time;
    };
    std::optional<Tap> previous;

    int count(SDL_Point point, Clock::time_point now)
    {
        if (previous && now - previous->time <= doubleTapInterval &&
            touchDistance(previous->point, point) <= doubleTapSlop) {
            reset();
            return 2;
        }
        previous = Tap{point, now};
        return 1;
    }

    void reset() { previous.reset(); }
};

struct PendingFileTap {
    FileRow row;
    Clock::time_point deadline;
};

bool isFingerEvent(Uint32 type)
{
    return type == SDL_FINGERDOWN || type == SDL_FINGERMOTION || type == SDL_FINGERUP;
}
constexpr int touchMenuButtonWidth = 72;
constexpr int selectAllButtonWidth = 100;
constexpr std::array touchMenuLabels{"Cut", "Copy", "Paste", "Select all"};
class App {
public:
    App(SDL_Window* window, SDL_Renderer* renderer)
        : window(window), canvas(renderer, bundledFolder("fonts") / interfaceFont.filename) {}

    int run(const fs::path& initialFile, const fs::path& fontOverride);

private:
    SDL_Window* window;
    Canvas canvas;
#ifdef __SWITCH__
    SwitchKeyboard switchKeyboard;
    std::optional<HidTouchState> switchFinger;
    std::optional<u64> switchTouchSample;
    SDL_Scancode nativeArrow = SDL_SCANCODE_UNKNOWN;
    Clock::time_point nativeArrowRepeatAt{};
    bool pollSwitchTouch(SDL_Event& event, bool foreground);
    bool pollNativeArrowRepeat(SDL_Event& event, Clock::time_point now);
    void showKeyboardDialog();
#endif
    bool waitForInput(SDL_Event& event, int timeout = -1, bool acceptKeyboard = true);
    bool readInput(SDL_Event& event, int timeout, bool acceptKeyboard);
    bool waitForDialogInput(SDL_Event& event, bool blinking, Clock::time_point edited);
    std::optional<Canvas> editorTypeface;
    std::vector<std::unique_ptr<SDL_GameController, decltype(&SDL_GameControllerClose)>> gamepads;
    std::vector<CustomEditorFont> customFonts;
    std::string editorFontKey = interfaceFont.key;
    float editorLineScale = 0.f;
    bool editorFontOverride = false;
    std::vector<EditorTab> tabs{EditorTab{}};
    MarkdownBackups markdownBackups;
    std::size_t activeTab = 0;
    unsigned nextUntitled = 2;
    std::optional<fs::path> directory;
    const fs::path draftDirectory = temporaryDirectory();
    std::vector<fs::path> files;
    std::vector<HistoryEntry> history;
    bool fileHistoryLoaded = false;
    bool filesNeedRefresh = true;
    std::vector<fs::path> clearedHistory;
    std::vector<HistoryEntry> removedDrafts;
    int removedDraftPage = 0;
    bool undoHistoryFirst = false;
    std::optional<fs::path> selectedHistory;
    std::optional<InlineRename> inlineRename;
    std::string status;
    Clock::time_point statusDeadline{};

    void setStatus(std::string message)
    {
        status = std::move(message);
        statusDeadline = Clock::now() + 10s;
    }
    std::string query;
    std::vector<std::size_t> matches;
    std::optional<std::size_t> activeMatch;
    Panel panelBeforeSearch = Panel::files;
    int scrollBeforeSearch = 0;
    bool sidebarBeforeSearch = false;
    bool querySelected = false;
    // Where the caret sits inside the search query, as an offset into query.
    std::size_t queryCaret = 0;
    std::optional<WritingDictionary> writingDictionary;
    std::optional<TranslationDictionary> translationDictionary;
    std::optional<SpellingDictionary> spellingDictionary;
    WritingLanguage writingLanguage = WritingLanguage::all;
    WritingView writingView = WritingView::synonyms;
    fs::path writingFolder;
    WritingSuggestions writing;
    Panel panel = Panel::files;
    Mode mode = Mode::live;
    bool sidebar = false;
    bool focusMode = false;
    bool minimalTopBar = false;
    bool settings = false;
    SettingsPage settingsPage = SettingsPage::root;
    bool searchFocused = false;
    ThemeMode themeMode = ThemeMode::automatic;
    ThemeColors lightColors = defaultColors(true);
    ThemeColors darkColors = defaultColors(false);
    Palette colors = makePalette(darkColors);
    bool systemLight = false;
    std::optional<ThemeColor> colorInput;
    std::string colorDraft;
    bool colorSelected = false;
    bool dragging = false;
    bool revealCursor = true;
    // Start of a pair the editor closed by itself, so Backspace can take both.
    std::optional<Document::Position> autoPair;
    bool showCounts = true;
    bool boldHeadings = false;
    bool showScrollbar = true;
    bool largerUi = defaultLargerUi;
    std::optional<double> scrollbarGrab;
    bool showHistory = false;
#ifdef _WIN32
    bool systemFileDialogs = false;
#endif
    std::optional<SettingsRow> settingsDropdown;
    std::optional<SettingsRow> settingsFocus;
    std::optional<int> dropdownFocus;
    std::size_t autosaveChoice = 0;
    bool colorPicker = false;
    int colorChoice = 0;
    ThemeColors customColors = defaultColors(false);
    int zoom = defaultZoom;
    float wheelZoomRemainder = 0;
    int editorWidth = defaultEditorWidth;
    bool fullEditorWidth = true;
    std::optional<Document> editorWidthInput;
    std::vector<int> lineTops;
    int layoutWidth = 0;
    int layoutZoom = 0;
    Mode layoutMode = Mode::live;
    std::size_t layoutActiveRow = 0;
    std::size_t layoutCursor = 0;
    std::size_t layoutRevision = 0;
    mutable std::vector<Heading> outlineCache;
    mutable std::optional<std::size_t> outlineRevision;
    int width = 1280;
    int height = 720;
    SDL_Point windowPixels{};
    SDL_Point renderSize{};
    Clock::time_point resizeCheckUntil{};
    int mouseX = -1;
    int mouseY = -1;
    int panelScroll = 0;
    int settingsScroll = 0;
    int dropdownScroll = 0;
    std::optional<TouchGesture> touch;
    TouchTaps touchTaps;
    std::optional<PendingFileTap> pendingFileTap;
    std::optional<SDL_Point> touchMenu;

    EditorTab& tab() { return tabs[activeTab]; }
    const EditorTab& tab() const { return tabs[activeTab]; }
    Document& document() { return tab().document; }
    const Document& document() const { return tab().document; }
    const Palette& palette() const { return colors; }
    bool lightTheme() const { return themeMode == ThemeMode::light || (themeMode == ThemeMode::automatic && systemLight); }
    ThemeColors themeColors() const { return themeMode == ThemeMode::custom ? customColors : presetColors(themeMode, systemLight); }
    void setCustomColor(ThemeColor role, SDL_Color value);
    SDL_Rect pickerCell(int index) const;
    void chooseSwatch(int index);
    bool sidebarVisible() const { return sidebar && !focusMode; }
    int panelWidth() const { return sidebarVisible() ? std::clamp(width / 4 + 22, panel == Panel::files ? 220 : 185, 320) : 0; }
    std::size_t lastLeftToolbarButton() const
    {
        if (!minimalTopBar) return toolbarRightStart - 1;
        return sidebarVisible() ? toolbarRightStart - 2 : 0;
    }
    int toolbarTarget() const
    {
        const auto count = minimalTopBar ? lastLeftToolbarButton() + 4 : toolbar.size();
        return width < static_cast<int>(count) * touchTarget + 48 ? 44 : touchTarget;
    }
    SDL_Rect searchField() const;
    SDL_Rect editorArea() const;
    SDL_Rect writingColumn() const;
    SDL_Rect titleRegion() const;
    SDL_Rect titleNameRect();
    SDL_Rect titleRenameRect() const;
    int editorScrollLimit();
    SDL_Rect scrollbarTrack() const;
    SDL_Rect scrollbarThumb(SDL_Rect track, int limit) const;
    bool startScrollbarDrag();
    void dragScrollbar();
    SDL_Rect toolbarRect(std::size_t index) const;
    SDL_Rect fileToolbarRect(std::size_t index) const;
    SDL_Rect addDocumentRect(std::size_t count) const;
    bool hit(SDL_Rect rect) const;
    int fontSize(int level) const;
    int naturalLineHeight(int size, int padding) const;
    Canvas& editorCanvas() { return editorTypeface && !tab().referenceDoc ? *editorTypeface : canvas; }
    WrappedLine layout(std::size_t row);
    void updateLineTops();
    int lineTop(std::size_t row);
    std::size_t hitRow(int y);
    std::size_t hitVisualRow(std::size_t row, const WrappedLine& line, int y);
    void moveToVisualRow(std::size_t row, const WrappedLine& line, std::size_t visualRow, float x, bool extend);
    void resize();
    void syncViewport(bool force = false);
    void enableGamepads();
    void connectGamepad(int index);
    void handleGamepadDevice(const SDL_Event& event);
    void dragSelection();
    void stopDragging();
    void selectWordOrLine(int clicks);
    const std::vector<Heading>& headings() const;
    std::vector<FileRow> fileRows();
    std::optional<std::size_t> openIndex(const fs::path& file) const;
    const fs::path& documentsDirectory();
    void refreshFiles();
    void loadHistory(bool draftsOnly = false);
    bool writeHistory(const std::vector<HistoryEntry>& updated);
    bool changeHistory(const std::vector<fs::path>& targets, bool visible, std::string_view temporaryName = {});
    const HistoryEntry* draftHistory(const fs::path& file) const;
    void removeHistoryEntries(std::vector<fs::path> targets, bool reportDrafts = false);
    void undoHistoryRemoval();
    int removedDraftRows() const;
    SDL_Rect removedDraftReportRect() const;
    SDL_Rect removedDraftReportButton(std::size_t index) const;
    void shiftRemovedDraftPage(int direction);
    void drawRemovedDraftReport();
    bool clickRemovedDraftReport();
    void expireTemporaryDrafts(std::int64_t now);
    bool writeTemporaryDraft(std::size_t index);
    void retireTemporaryDraft(EditorTab& entry);
    std::chrono::seconds temporaryCleanupDelay() const;
    bool inHistory(const fs::path& file) const;
    std::vector<fs::path> closedHistory();
    std::optional<std::size_t> fileRowAtPointer(std::size_t count) const;
    bool selectHistoryAtPointer();
    void showPanel(Panel next);
    void activate(std::size_t index);
    void markChanged();
    void insertText(std::string_view input, Document::EditGroup group = Document::EditGroup::separate);
    std::optional<Link> linkAtPointer(bool webLinks);
    bool clickLink(bool webLinks);
    bool save(std::size_t index, fs::path target = {});
    bool saveManually(fs::path target = {});
    void saveAs();
    void open(fs::path file);
    void openReference(ReferenceDoc reference);
    void newDocument();
    void newSavedDocument();
    std::optional<std::string> promptText(const char* title, std::string value, const char* acceptLabel = "OK");
    fs::path browsePath(bool folder, std::string_view suggested = {}, const fs::path& startFolder = {});
#ifdef _WIN32
    std::optional<fs::path> nativeFileDialog(bool folder, std::string_view suggested = {}, const fs::path& startFolder = {});
#endif
    fs::path saveLocation(std::string_view suggested);
    void dimEditor();
    SDL_Rect popupCloseRect(SDL_Rect box) const;
    SDL_Rect drawPopupClose(SDL_Rect box);
    void openDialog();
    void openPath(const fs::path& path);
    void importFolder(const fs::path& folder);
    int chooseAction(const char* title, const std::string& message, const std::vector<const char*>& labels,
                     int primary = 0, const char* toggleLabel = nullptr, bool* toggle = nullptr);
    void confirmClearHistory();
#ifdef __SWITCH__
    void showHbmenuFavorites();
#endif
    void startRename(const FileRow& row, bool inTitle = false);
    bool applyRename(const FileRow& row, std::string_view name);
    bool commitRename();
    std::optional<std::size_t> renameRowIndex(const std::vector<FileRow>& rows) const;
    std::string_view fileRowStatus(const FileRow& row) const;
    int fileRowStatusX(std::string_view status);
    SDL_Rect renameFieldRect(std::size_t index, const FileRow& row);
    bool keepTemporaryDraft(std::size_t index);
    bool isCloseRequest(const SDL_Event& event) const;
    bool closeAll(bool quitting);
    void removeTab(std::size_t index);
    void closeTab(std::size_t index);
    void loadSettings();
    bool saveSettings();
    void resetToDefaults();
    void refreshCustomFonts();
    void showCustomFontsFolder();
    int editorFontIndex(std::string_view key) const;
    bool applyEditorFont(int index);
    int dropdownCount(SettingsRow row) const;
    std::string_view dropdownLabel(SettingsRow row, int index) const;
    void updateTheme(bool refreshSystem = false);
    const SettingsPageLayout& settingsLayout() const;
    int settingsContentHeight() const;
    SDL_Rect settingsRect() const;
    SDL_Rect settingsBackRect() const;
    SDL_Rect fontFolderButton() const;
    std::string_view settingsLabel(SettingsRow row) const;
    int& activeSettingsScroll();
    void showSettingsPage(SettingsPage page);
    void dismissSettings();
    void revealSettingsRow(int index);
    void activateSettingsRow(SettingsRow row);
    SDL_Rect dropdownMenu() const;
    int dropdownSelection(SettingsRow row) const;
    void closeSettingsDropdown();
    void chooseDropdownOption(int index);
    SDL_Rect settingsRow(std::size_t index) const;
    int settingsScrollLimit() const;
    SDL_Rect hexField(std::size_t index) const;
    SDL_Rect editorWidthField() const;
    SDL_Rect editorWidthToggle() const;
    void setEditorWidth(int width, bool full);
    void finishEditorWidth(bool save);
    void inputEditorWidth(std::string_view input);
    SDL_Rect swatch(std::size_t index) const;
    void changeMode(ThemeMode mode);
    void selectColor(ThemeColor role);
    void finishColor(bool save);
    void inputColor(std::string_view input);
    void settingsKey(SDL_Keysym key);
    void clickSettings();
    void toggleMinimalTopBar();
    void toggleFocusMode();
    bool isFullscreen() const;
    void toggleFullscreen();
    int saveTimeout(Clock::time_point now) const;
    void checkSaveDeadlines(Clock::time_point now);
    void openSearch();
    void closeSearch();
    void updateMatches(bool reveal);
    void addToQuery(std::string_view input);
    std::size_t queryStep(std::size_t offset, bool backwards) const;
    void setQueryCaretFromPointer();
    SDL_Rect searchInputRect() const;
    void selectMatch(std::size_t index);
    void findNext(bool backwards = false);
    bool writingVisible() const { return sidebarVisible() && panel == Panel::writing; }
    int writingFooterTop() const { return height - writingFooterHeight; }
    SDL_Rect writingLanguageButton(std::size_t index) const;
    SDL_Rect writingViewButton(std::size_t index) const;
    SDL_Rect writingFolderButton() const;
    SDL_Rect writingWordRow() const;
    void chooseWritingFolder();
    void setWritingFolder(const fs::path& folder);
    SpellingDictionary& spelling();
    TextRanges spellingWords(std::size_t row, const TextRanges& excluded) const;
    void updateWriting();
    void lookupWritingCompletion(std::string_view word);
    void lookupWritingAlternatives(std::string_view word);
    void applyWriting(std::string_view replacement);
    bool writingShortcut(bool cycleAlternatives);
    void clickWriting();
    void apply(const Format& format, bool useLineAtEnd);
    void shortcut(SDL_Keysym key);
    void changeTextZoom(int steps);
    void action(Action value);
    void click(int clicks, std::optional<Clock::time_point> touchTime = {});
    void checkFileTap(Clock::time_point now);
    void placeCaret(bool extend);
    std::optional<std::size_t> taskAtPointer();
    bool clickTask();
    ScrollArea scrollArea() const;
    int sidebarScrollLimit();
    void scrollBy(ScrollArea area, int y);
    void scroll(int delta);
    void mouseWheel(const SDL_MouseWheelEvent& event);
    SDL_Point fingerPoint(const SDL_TouchFingerEvent& event) const;
    void fingerEvent(const SDL_TouchFingerEvent& event, Clock::time_point now);
    void moveTouch(SDL_Point point);
    void checkTouchHold(Clock::time_point now);
    int waitTimeout(Clock::time_point now) const;
    SDL_Rect touchMenuRect() const;
    void draw(bool present = true);
    void drawToolbar();
    void drawSidebar();
    void drawFileSidebar();
    void drawWriting();
    void drawWritingFooter();
    void drawWritingTooltip();
    void drawOutlineFooter();
    void drawDocument();
    void drawSearch();
    void drawSearchContext(std::size_t match, int y, int width);
    void drawSettings();
    void drawEditorWidth(bool overPopup);
    void drawColorSetting(std::size_t index, bool overPopup);
    void drawTouchMenu();
    void drawFormat(const Format& format, float x, int y);
};
SDL_Rect App::editorArea() const
{
    const int top = focusMode ? inset : topHeight + 18;
    return {panelWidth(), top, std::max(1, width - panelWidth()), std::max(1, height - top - 8)};
}

SDL_Rect App::writingColumn() const
{
    auto area = editorArea();
    const int gutter = focusMode ? 2 * toolbarTarget() + 16 : showScrollbar ? 32 : inset;
    const int available = std::max(1, area.w - 2 * gutter);
    const int limit = editorWidthInput ? parseEditorWidth(editorWidthInput->text).value_or(editorWidth) : editorWidth;
    const int columnWidth = fullEditorWidth ? available : std::min(available, limit);
    area.x += (area.w - columnWidth) / 2;
    area.w = columnWidth;
    return area;
}

SDL_Rect App::titleRegion() const
{
    if (focusMode) return {};
    const auto left = toolbarRect(lastLeftToolbarButton());
    const int start = left.x + left.w + 8;
    const int available = toolbarRect(toolbarRightStart).x - 8 - start;
    if (available < 64) return {};
    return {start, 0, available, topHeight};
}

SDL_Rect App::titleNameRect()
{
    const auto region = titleRegion();
    const auto filename = displayFileName(fs::u8path(tab().name()));
    const int nameWidth = std::min(region.w, static_cast<int>(std::ceil(canvas.width(filename, 17))));
    return {region.x + (region.w - nameWidth) / 2, 14, nameWidth, 36};
}

SDL_Rect App::titleRenameRect() const
{
    auto region = titleRegion();
    region.y = (topHeight - touchTarget) / 2;
    region.h = touchTarget;
    return region;
}

SDL_Rect App::toolbarRect(std::size_t index) const
{
    if (focusMode && index < onigiriToolbarIndex) return {};
    if (minimalTopBar && index < onigiriToolbarIndex &&
        index > lastLeftToolbarButton() && index != toolbarRightStart) return {};

    constexpr int margin = 8;
    const int target = toolbarTarget();
    if (minimalTopBar && index == toolbarRightStart) {
        const auto rightCount = static_cast<int>(toolbar.size() - onigiriToolbarIndex + 1);
        return {width - margin - rightCount * target, margin, target, target};
    }

    const int separatorGap = target == touchTarget ? 8 : 0;
    if (index >= toolbarRightStart) {
        const auto fromRight = static_cast<int>(toolbar.size() - index);
        const int gap = (index < toolbarRightStart + 3 ? separatorGap : 0) +
                        (index == toolbarRightStart ? separatorGap : 0);
        return {width - margin - fromRight * target - gap, margin, target, target};
    }
    const int gap = index == toolbarRightStart - 1 ? separatorGap : 0;
    return {margin + static_cast<int>(index) * target + gap, margin, target, target};
}

SDL_Rect App::searchField() const
{
    return {12, topHeight + 12, panelWidth() - 24, touchTarget};
}

SDL_Rect App::searchInputRect() const
{
    const auto field = searchField();
    return {field.x + 34, field.y + 4, field.w - 43, field.h - 8};
}

SDL_Rect App::fileToolbarRect(std::size_t index) const
{
    const int left = index == clearHistoryButton ? panelWidth() - touchTarget - 8
                                                 : 8 + static_cast<int>(index) * touchTarget;
    return {left, topHeight + 10, touchTarget, touchTarget};
}
SDL_Rect App::addDocumentRect(std::size_t count) const
{
    const int limit = height - fileListBottomMargin - newDocumentRowHeight;
    const int afterRows = fileListTop + static_cast<int>(count) * rowHeight - panelScroll;
    return {8, std::min(afterRows, limit), panelWidth() - 16, newDocumentRowHeight};
}
bool App::hit(SDL_Rect rect) const
{
    const SDL_Point mouse{mouseX, mouseY};
    return SDL_PointInRect(&mouse, &rect) == SDL_TRUE;
}

int App::fontSize(int level) const
{
    constexpr std::array sizes{22, 36, 30, 26, 23, 21, 19};
    return sizes[level] * zoom / 100;
}

int App::naturalLineHeight(int size, int padding) const
{
    const float scale = editorFontOverride || tab().referenceDoc ? 0.f : editorLineScale;
    return std::max(size + padding, static_cast<int>(std::ceil(size * scale)));
}

WrappedLine App::layout(std::size_t row)
{
    const auto line = document().line(row);
    const bool code = document().codeLines[row];
    const bool active = !tab().referenceDoc && row == document().rowAt(document().cursor);
    const auto presentation = mode == Mode::edit ? LinePresentation::edit
        : active ? LinePresentation::liveSource : LinePresentation::preview;
    const auto caret = presentation == LinePresentation::liveSource
        ? std::optional{document().cursor - document().lines[row]} : std::nullopt;
    const auto& comments = document().commentRanges[row];
    const int level = !code &&
        (comments.empty() || comments.front().first != 0) ? headingLevel(line) : 0;
    const int size = fontSize(level);
    const int rowHeight = naturalLineHeight(size, level == 0 ? 11 : 10);
    const auto& item = document().listItems[row];
    const int firstHeight = mode == Mode::live && item && item->checkbox
        ? std::max(touchTarget, rowHeight) : rowHeight;
    return wrapLine(layoutLine(editorCanvas(), line, size, presentation, code, document().fenceLines[row],
                               item, comments, caret, boldHeadings),
                    static_cast<float>(std::max(1, writingColumn().w - 4)), firstHeight, rowHeight);
}

void App::updateLineTops()
{
    const auto count = document().lines.size();
    const auto cursor = document().cursor;
    const auto activeRow = document().rowAt(cursor);
    const int columnWidth = writingColumn().w;
    const auto& change = document().lineChange();
    const bool edited = change.revision != layoutRevision;
    const bool incremental = edited && change.revision == layoutRevision + 1;
    if (lineTops.empty() || layoutWidth != columnWidth || layoutZoom != zoom || layoutMode != mode ||
        (edited && !incremental)) {
        lineTops.resize(count + 1);
        lineTops[0] = 0;
        for (std::size_t row = 0; row < count; ++row) {
            lineTops[row + 1] = lineTops[row] + layout(row).height();
        }
        layoutWidth = columnWidth;
        layoutZoom = zoom;
        layoutMode = mode;
    } else {
        const auto shiftTops = [&](std::size_t from, int delta) {
            if (delta) {
                for (auto i = from; i <= count; ++i) lineTops[i] += delta;
            }
        };
        auto previousActive = layoutActiveRow;
        if (incremental) {
            const int oldBottom = lineTops[change.oldEnd];
            if (change.oldEnd != change.newEnd) {
                lineTops.erase(lineTops.begin() + change.first + 1, lineTops.begin() + change.oldEnd + 1);
                lineTops.insert(lineTops.begin() + change.first + 1, change.newEnd - change.first, 0);
            }
            for (auto row = change.first; row < change.newEnd; ++row) {
                lineTops[row + 1] = lineTops[row] + layout(row).height();
            }
            shiftTops(change.newEnd + 1, lineTops[change.newEnd] - oldBottom);
            if (previousActive >= change.oldEnd) {
                previousActive = previousActive - change.oldEnd + change.newEnd;
            } else if (previousActive >= change.first) {
                previousActive = count;
            }
        }
        if (mode == Mode::live && !tab().referenceDoc && (edited || cursor != layoutCursor)) {
            const auto updateHeight = [&](std::size_t row) {
                if (incremental && row >= change.first && row < change.newEnd) return;
                shiftTops(row + 1, layout(row).height() - (lineTops[row + 1] - lineTops[row]));
            };
            if (previousActive < count && previousActive != activeRow) updateHeight(previousActive);
            updateHeight(activeRow);
        }
    }
    layoutRevision = change.revision;
    layoutActiveRow = activeRow;
    layoutCursor = cursor;
}

int App::lineTop(std::size_t row)
{
    updateLineTops();
    return lineTops[row];
}

std::size_t App::hitRow(int y)
{
    updateLineTops();
    const int offset = std::max(0, y - editorArea().y + tab().scrollY);
    const auto after = std::upper_bound(lineTops.begin(), lineTops.end() - 1, offset);
    return static_cast<std::size_t>(after - lineTops.begin() - 1);
}

std::size_t App::hitVisualRow(std::size_t row, const WrappedLine& line, int y)
{
    return line.rowAt(y - editorArea().y + tab().scrollY - lineTop(row));
}

void App::moveToVisualRow(std::size_t row, const WrappedLine& line, std::size_t visualRow, float x, bool extend)
{
    const auto& visual = line.rows[visualRow];
    const auto offset = visual.position(x);
    document().move(document().lines[row] + offset, extend);
    tab().caretAtWrapEnd = visualRow + 1 < line.rows.size() && offset == visual.end;
}

const std::vector<Heading>& App::headings() const
{
    const auto revision = document().lineChange().revision;
    if (outlineRevision == revision) return outlineCache;
    outlineRevision = revision;
    outlineCache.clear();
    for (std::size_t row = 0; row < document().lines.size(); ++row) {
        const auto line = document().line(row);
        const auto& comments = document().commentRanges[row];
        if (const int level = headingLevel(line); level && !document().codeLines[row] &&
            (comments.empty() || comments.front().first != 0)) {
            outlineCache.push_back({row, level, trimRight(line.substr(level + 1))});
        }
    }
    return outlineCache;
}

const fs::path& App::documentsDirectory()
{
    if (!directory) directory = canonicalPath(defaultDirectory());
    return *directory;
}

void App::refreshFiles()
{
    if (!filesNeedRefresh) return;
    if (!fileHistoryLoaded) loadHistory();
    files.clear();
    const auto append = [&](fs::path file) {
        const auto record = std::find_if(history.begin(), history.end(), [&](const HistoryEntry& entry) {
            return samePath(entry.file, file);
        });
        if ((record == history.end() || record->visible) && !inHistory(file)) files.push_back(std::move(file));
    };

    std::error_code error;
    for (fs::directory_iterator entries(documentsDirectory(), error), end; !error && entries != end;
         entries.increment(error)) {
        const auto extension = entries->path().extension().u8string();
        std::error_code typeError;
        if ((isMarkdownFile(entries->path()) || extension == ".txt") &&
            entries->is_regular_file(typeError)) {
            const auto file = canonicalPath(entries->path());
            if (!insideTemporaryDirectory(file, draftDirectory)) append(file);
        }
    }
    for (const auto& entry : history) {
        if (!entry.visible || inHistory(entry.file)) continue;
        std::error_code typeError;
        if (!entry.temporaryName.empty() &&
            (!isTemporaryDraftPath(entry.file, draftDirectory) || !fs::is_regular_file(entry.file, typeError))) continue;
        files.push_back(entry.file);
    }
    std::sort(files.begin(), files.end());
    filesNeedRefresh = false;
}

void App::loadHistory(bool draftsOnly)
{
    filesNeedRefresh = true;
    std::vector<HistoryEntry> loaded;
    const auto read = [&](const fs::path& path, bool drafts) {
        std::ifstream input(path);
        std::string line;
        while (std::getline(input, line)) {
            std::istringstream row(line);
            bool visible;
            std::string name;
            if (!(row >> visible >> std::quoted(name)) || name.empty()) continue;
            HistoryEntry entry{fs::u8path(name), visible};
            if (drafts) {
                if (!isTemporaryDraftPath(entry.file, draftDirectory) ||
                    !(row >> std::quoted(entry.temporaryName) >> entry.removeAfter) ||
                    entry.temporaryName.empty()) continue;
            } else if (insideTemporaryDirectory(entry.file, draftDirectory)) continue;
            loaded.push_back(std::move(entry));
        }
    };
    if (draftsOnly) {
        history.erase(std::remove_if(history.begin(), history.end(), [](const HistoryEntry& entry) {
            return !entry.temporaryName.empty();
        }), history.end());
        loaded = std::move(history);
    } else {
        read(historyPath(), false);
        fileHistoryLoaded = true;
    }
    if (!draftDirectory.empty() && samePath(canonicalPath(draftDirectory), draftDirectory)) {
        read(draftDirectory / "history.txt", true);
    }
    history = std::move(loaded);
}

bool App::writeHistory(const std::vector<HistoryEntry>& updated)
{
    const auto serialize = [](const std::vector<HistoryEntry>& entries, bool drafts) {
        std::ostringstream data;
        for (const auto& entry : entries) {
            if (drafts != !entry.temporaryName.empty()) continue;
            data << entry.visible << ' ' << std::quoted(entry.file.u8string());
            if (drafts) data << ' ' << std::quoted(entry.temporaryName) << ' ' << entry.removeAfter;
            data << '\n';
        }
        return data.str();
    };
    const auto write = [&](const fs::path& storage, const std::string& data) {
        if (storage.empty()) return false;
        std::error_code error;
        fs::create_directories(storage.parent_path(), error);
        return !error && writeFileAtomically(storage, data);
    };
    const auto previousFiles = serialize(history, false);
    const auto nextFiles = serialize(updated, false);
    const auto previousDrafts = serialize(history, true);
    const auto nextDrafts = serialize(updated, true);
    if (previousFiles != nextFiles && !write(historyPath(), nextFiles)) return false;
    if (previousDrafts != nextDrafts &&
        (draftDirectory.empty() || !samePath(canonicalPath(draftDirectory), draftDirectory) ||
         !write(draftDirectory / "history.txt", nextDrafts))) {
        if (previousFiles != nextFiles) write(historyPath(), previousFiles);
        return false;
    }
    return true;
}

const HistoryEntry* App::draftHistory(const fs::path& file) const
{
    if (!isTemporaryDraftPath(file, draftDirectory)) return nullptr;
    const auto match = std::find_if(history.begin(), history.end(), [&](const HistoryEntry& entry) {
        return !entry.temporaryName.empty() && samePath(entry.file, file);
    });
    return match == history.end() ? nullptr : &*match;
}

bool App::changeHistory(const std::vector<fs::path>& targets, bool visible, std::string_view temporaryName)
{
    if (targets.empty()) return true;
    loadHistory();
    auto updated = history;
    bool changed = false;
    for (const auto& target : targets) {
        const auto match = std::find_if(updated.begin(), updated.end(), [&](const HistoryEntry& entry) {
            return samePath(entry.file, target);
        });
        const bool temp = isTemporaryDraftPath(target, draftDirectory);
        if (insideTemporaryDirectory(target, draftDirectory) && !temp) continue;
        if (match == updated.end()) {
            if (temp && temporaryName.empty()) continue;
            updated.push_back({target, visible, std::string(temporaryName)});
            changed = true;
        } else {
            if (temp && temporaryName.empty() && visible) {
                std::error_code error;
                if (!fs::is_regular_file(target, error)) continue;
            }
            if (visible && match->file != target) {
                match->file = target;
                changed = true;
            }
            if (!temporaryName.empty() && match->temporaryName != temporaryName) {
                match->temporaryName = temporaryName;
                changed = true;
            }
            if (match->visible != visible) {
                match->visible = visible;
                match->removeAfter = temp && !visible
                    ? historyTime() + std::chrono::duration_cast<std::chrono::milliseconds>(temporaryCleanupDelay()).count()
                    : 0;
                changed = true;
            }
        }
    }
    if (changed && !writeHistory(updated)) {
        setStatus("Could not save file history.");
        return false;
    }
    history = std::move(updated);
    return true;
}

void App::removeHistoryEntries(std::vector<fs::path> targets, bool reportDrafts)
{
    if (targets.empty() || !changeHistory(targets, false)) return;
    selectedHistory.reset();
    panelScroll = std::min(panelScroll, sidebarScrollLimit());
    removedDrafts.clear();
    removedDraftPage = 0;
    if (reportDrafts) {
        for (const auto& file : targets) {
            if (const auto* draft = draftHistory(file); draft && draft->removeAfter > 0) {
                removedDrafts.push_back(*draft);
            }
        }
        std::sort(removedDrafts.begin(), removedDrafts.end(), [](const auto& left, const auto& right) {
            return left.temporaryName < right.temporaryName;
        });
    }
    clearedHistory = std::move(targets);
    undoHistoryFirst = true;
    if (removedDrafts.empty()) setStatus("Removed from history. Press Ctrl+Z to undo.");
    else status.clear();
}

void App::undoHistoryRemoval()
{
    expireTemporaryDrafts(historyTime());
    auto available = clearedHistory;
    available.erase(std::remove_if(available.begin(), available.end(), [&](const fs::path& file) {
        std::error_code error;
        return isTemporaryDraftPath(file, draftDirectory) && !fs::is_regular_file(file, error);
    }), available.end());
    if (changeHistory(available, true)) {
        clearedHistory.clear();
        removedDrafts.clear();
        undoHistoryFirst = false;
        setStatus(available.empty() ? "The temporary copies have already been deleted." :
                                      "Available entries restored to file history.");
    }
}

void App::expireTemporaryDrafts(std::int64_t now)
{
    const auto expired = [&](const HistoryEntry& entry) {
        return !entry.visible && entry.removeAfter > 0 && entry.removeAfter <= now;
    };
    if (std::none_of(history.begin(), history.end(), expired)) return;
    loadHistory(true);
    auto updated = history;
    bool changed = false;
    updated.erase(std::remove_if(updated.begin(), updated.end(), [&](HistoryEntry& entry) {
        if (!expired(entry)) return false;
        if (entry.temporaryName.empty() || !isTemporaryDraftPath(entry.file, draftDirectory) ||
            !samePath(canonicalPath(entry.file), entry.file)) {
            entry.removeAfter = 0;
            changed = true;
            return false;
        }
        if (openIndex(entry.file)) {
            entry.removeAfter = now + 30000;
            changed = true;
            return false;
        }
        std::error_code error;
        const auto type = fs::symlink_status(entry.file, error).type();
        if (type != fs::file_type::regular && type != fs::file_type::not_found) {
            entry.removeAfter = now + 30000;
            changed = true;
            return false;
        }
        if (type == fs::file_type::regular) fs::remove(entry.file, error);
        else error.clear();
        if (error) {
            entry.removeAfter = now + 30000;
            changed = true;
            return false;
        }
        fs::remove(entry.file.parent_path(), error);
        changed = true;
        return true;
    }), updated.end());
    if (changed) {
        writeHistory(updated);
        history = std::move(updated);
    }
}

bool App::inHistory(const fs::path& file) const
{
    return std::any_of(files.begin(), files.end(), [&](const fs::path& item) { return samePath(item, file); });
}

std::vector<fs::path> App::closedHistory()
{
    refreshFiles();
    std::vector<fs::path> result;
    for (const auto& file : files) {
        if (!openIndex(file)) result.push_back(file);
    }
    return result;
}

std::optional<std::size_t> App::fileRowAtPointer(std::size_t count) const
{
    if (!sidebarVisible() || panel != Panel::files || mouseX < 0 || mouseX >= panelWidth() ||
        mouseY < fileListTop || mouseY >= addDocumentRect(count).y) return {};
    const auto index = static_cast<std::size_t>((mouseY - fileListTop + panelScroll) / rowHeight);
    return index < count ? std::optional(index) : std::nullopt;
}

bool App::selectHistoryAtPointer()
{
    if (!sidebarVisible() || panel != Panel::files) return false;
    const auto rows = fileRows();
    const auto index = fileRowAtPointer(rows.size());
    if (!index) return false;
    const auto& row = rows[*index];
    const auto& file = row.tab ? (tabs[*row.tab].document.path.empty() ? tabs[*row.tab].temporaryPath :
                                  tabs[*row.tab].document.path) : row.file;
    if (!inHistory(file)) return false;
    selectedHistory = file;
    return true;
}
void App::showPanel(Panel next)
{
    const bool changed = !sidebar || panel != next;
    sidebar = true;
    searchFocused = false;
    writing = {};
    panel = next;
    panelScroll = 0;
    if (panel == Panel::files) loadHistory();
    if (changed) saveSettings();
}

std::optional<std::size_t> App::openIndex(const fs::path& file) const
{
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        if (samePath(tabs[i].document.path, file) || samePath(tabs[i].temporaryPath, file)) return i;
    }
    return {};
}

std::vector<FileRow> App::fileRows()
{
    refreshFiles();
    std::vector<FileRow> rows;
    rows.reserve(tabs.size() + files.size());
    for (std::size_t i = 0; i < tabs.size(); ++i) rows.push_back({{}, i});
    if (!showHistory) return rows;
    for (const auto& file : files) {
        if (!openIndex(file)) rows.push_back({file, {}});
    }
    return rows;
}

void App::activate(std::size_t index)
{
    if (activeTab < tabs.size()) document().finishEditGroup();
    stopDragging();
    activeTab = index;
    outlineRevision.reset();
    lineTops.clear();
    writing = {};
    if (panel == Panel::writing) panelScroll = 0;
    touchMenu.reset();
    closeSearch();
    query.clear();
    queryCaret = 0;
    matches.clear();
    activeMatch.reset();
    setStatus(tab().saveFailed ? "Could not save this document. Your changes are still open." : "");
    revealCursor = false;
    if (panel == Panel::files) {
        const int row = static_cast<int>(index) * rowHeight;
        const int viewHeight = std::max(rowHeight, height - fileListBottomMargin - fileListTop - newDocumentRowHeight);
        panelScroll = std::clamp(panelScroll, std::max(0, row + rowHeight - viewHeight), row);
    }
}

// Typing one of these opens the matching partner right behind the cursor.
char pairCloser(char typed)
{
    switch (typed) {
        case '(': return ')';
        case '[': return ']';
        case '{': return '}';
        case '"': return '"';
        case '\'': return '\'';
        case '`': return '`';
        default: return 0;
    }
}

// Typing one of these closes a pair that is already open under the cursor.
char pairOpener(char typed)
{
    switch (typed) {
        case ')': return '(';
        case ']': return '[';
        case '}': return '{';
        case '"': return '"';
        case '\'': return '\'';
        case '`': return '`';
        default: return 0;
    }
}

// True when the two characters at offset are a pair with nothing inside, like () or "".
bool emptyPair(const Document& doc, Document::Position offset)
{
    if (offset + 1 >= doc.text.size()) return false;
    const auto closer = pairCloser(doc.text[offset]);
    return closer != 0 && doc.text[offset + 1] == closer;
}

void App::insertText(std::string_view input, Document::EditGroup group)
{
    auto& doc = document();
    const auto revision = doc.lineChange().revision;
    if (group == Document::EditGroup::typing && doc.wrapSelectionWithMarkdown(input)) {
        if (doc.lineChange().revision != revision) markChanged();
        return;
    }
    const auto begin = doc.selectionStart();
    const auto end = doc.selectionEnd();
    const auto row = doc.rowAt(begin);
    const auto start = doc.lines[row];
    const auto line = doc.line(row);
    if (group == Document::EditGroup::typing && begin == end && !doc.codeLines[row] &&
        (input == "*" || input == "**" || input == "=" || input == "==" || input == "~" || input == "~~")) {
        constexpr auto length = Document::markdownMarkerLength;
        const char marker = input.front();
        const auto generated = std::find_if(doc.markdownPairs.begin(), doc.markdownPairs.end(), [&](const auto& pair) {
            return pair.marker == marker && pair.close <= begin && begin + input.size() <= pair.close + length;
        });
        if (generated != doc.markdownPairs.end()) {
            const auto first = line.find_first_not_of(' ');
            if (marker == '~' && input.size() == 1 && first <= 3 && generated->open == start + first &&
                begin == generated->close && begin - generated->open == length) {
                // Three tildes at the start of a line open a code fence.
                doc.replaceAt(begin, begin + length, input, 1, false, group);
                markChanged();
                return;
            }
            doc.move(begin + input.size());
            tab().desiredColumn.reset();
            tab().caretAtWrapEnd = false;
            revealCursor = true;
            return;
        }
        const bool finishesOpening = input.size() == 1 && begin > start && doc.text[begin - 1] == marker &&
            (begin == start + 1 || doc.text[begin - 2] != marker);
        if (finishesOpening || input.size() == length) {
            doc.insertMarkdownPair(begin, marker, input.size());
            markChanged();
            return;
        }
    }
    if (group == Document::EditGroup::typing && begin != end && input.size() == 1) {
        if (const char closer = pairCloser(input.front())) {
            std::string wrapped(1, input.front());
            wrapped += doc.selected();
            wrapped += closer;
            doc.replace(wrapped);
            markChanged();
            return;
        }
    }
    if (begin == end && input.size() == 1) {
        const char typed = input.front();
        // A quote inside a word is an apostrophe, so "don't" stays a plain quote.
        const bool apostrophe = (typed == '\'' || typed == '"') && begin > 0 &&
            (std::isalnum(static_cast<unsigned char>(doc.text[begin - 1])) || doc.text[begin - 1] == '\'');
        if (const auto closer = apostrophe ? '\0' : pairCloser(typed)) {
            doc.replaceAt(begin, end, std::string{typed, closer}, 1, false, Document::EditGroup::typing);
            markChanged();
            autoPair = begin;
            return;
        }
        // Typing the closing character again just steps over the one already there.
        if (const auto opener = pairOpener(typed); opener && begin > 0 && doc.text[begin - 1] == opener &&
            begin < doc.text.size() && doc.text[begin] == typed) {
            doc.move(begin + 1);
            tab().desiredColumn.reset();
            revealCursor = true;
            return;
        }
    }
    if (!doc.codeLines[row] && end <= start + line.size() && !input.empty() &&
        input.find_first_not_of('-') == std::string_view::npos) {
        auto updated = std::string(line);
        updated.replace(begin - start, end - begin, input);
        if (updated.size() > 3 && updated.find_first_not_of('-') == std::string::npos) {
            if (line != "---") {
                doc.replaceAt(start, start + line.size(), "---", 3);
                markChanged();
            } else {
                doc.move(start + 3);
                revealCursor = true;
            }
            return;
        }
    }
    doc.replace(input, group);
    markChanged();
}

void App::markChanged()
{
    auto& entry = tab();
    const bool copiedReference = entry.referenceDoc && entry.document.text != entry.lastSaved;
    if (copiedReference) {
        entry.referenceDoc.reset();
        entry.untitledName = displayFileName(fs::u8path(entry.untitledName)) + " (copy).md";
    }
    if (copiedReference) lineTops.clear();
    entry.caretAtWrapEnd = false;
    writing = {};
    autoPair.reset();
    undoHistoryFirst = false;
    entry.desiredColumn.reset();
    entry.edited(Clock::now());
    if (copiedReference && writeTemporaryDraft(activeTab)) setStatus("Editing a temporary copy.");
    if (!entry.dirty()) retireTemporaryDraft(entry);
    if (panel == Panel::search) updateMatches(false);
    revealCursor = true;
}

bool App::writeTemporaryDraft(std::size_t index)
{
    auto& entry = tabs[index];
    std::error_code error;
    if (entry.temporaryPath.empty() && !draftDirectory.empty()) {
        fs::create_directories(draftDirectory, error);
        if (!error && samePath(canonicalPath(draftDirectory), draftDirectory)) {
            const auto stamp = Clock::now().time_since_epoch().count();
            const auto wall = historyTime();
            for (int suffix = 0; suffix < 16 && !error; ++suffix) {
                const auto folder = draftDirectory / ("draft-" + std::to_string(wall) + "-" +
                    std::to_string(stamp) + "-" + std::to_string(suffix));
                if (fs::create_directory(folder, error)) {
                    entry.temporaryPath = folder / "draft.md";
                    break;
                }
            }
        }
    }
    const auto& file = entry.temporaryPath;
    if (file.empty() || !isTemporaryDraftPath(file, draftDirectory) ||
        !samePath(canonicalPath(file), file) ||
        !writeFileAtomically(file, entry.document.text) || !changeHistory({file}, true, entry.name())) {
        entry.retryRecoveryAt = Clock::now() + 30s;
        setStatus("Could not store a temporary copy. Your changes remain open.");
        return false;
    }
    entry.recoveryWritten = true;
    entry.firstEdit.reset();
    entry.retryRecoveryAt = {};
    return true;
}

void App::retireTemporaryDraft(EditorTab& entry)
{
    if (entry.temporaryPath.empty()) return;
    if (changeHistory({entry.temporaryPath}, false)) {
        entry.temporaryPath.clear();
        entry.recoveryWritten = false;
    }
}

bool App::save(std::size_t index, fs::path target)
{
    auto& entry = tabs[index];
    if (entry.referenceDoc) return false;
    auto& doc = entry.document;
    if (target.empty()) target = doc.path;
    std::error_code error;
    if (target.empty()) {
        target = saveLocation(entry.untitledName);
        if (target.empty()) return false;
    }
    const auto requestedPath = target;
    target = canonicalPath(target);
    if (insideTemporaryDirectory(target, draftDirectory) ||
        insideTemporaryDirectory(requestedPath.lexically_normal(), draftDirectory)) {
        setStatus("Choose a permanent location outside OniMD's temporary folder.");
        return false;
    }
    if (const auto other = openIndex(target); other && *other != index) {
        setStatus("That file is already open in another document.");
        return false;
    }
    if (!error && samePath(doc.path, target) && fs::exists(target, error)) {
        if (!entry.dirty()) {
            retireTemporaryDraft(entry);
            entry.saved();
            return true;
        }
        std::string onDisk;
        if (!readMarkdown(target, onDisk) || normalizeText(onDisk) != entry.lastSaved) {
            setStatus("The file changed on disk. Use Save As to keep your changes.");
            entry.saveFailed = true;
            return false;
        }
    }
    if (error || !markdownBackups.save(target, doc.text)) {
        setStatus("Could not save " + entry.name() + ". Your changes are still open.");
        entry.saveFailed = true;
        return false;
    }
    const bool newPath = !samePath(doc.path, target);
    doc.path = std::move(target);
    status.clear();
    retireTemporaryDraft(entry);
    entry.saved();
    if (newPath) changeHistory({doc.path}, true);
    else filesNeedRefresh = true;
    return true;
}

bool App::saveManually(fs::path target)
{
    if (!save(activeTab, std::move(target))) return false;
    const auto stateFile = lastSaveDirectoryPath();
    std::error_code error;
    if (!stateFile.empty()) fs::create_directories(stateFile.parent_path(), error);
    if (stateFile.empty() || error ||
        !writeFileAtomically(stateFile, document().path.parent_path().u8string())) {
        setStatus("Document saved. Could not remember the save folder.");
    }
    return true;
}

void App::saveAs()
{
    if (tab().referenceDoc) return;
    const auto target = saveLocation(tab().name());
    if (!target.empty()) saveManually(target);
}

void App::open(fs::path file)
{
    if (file.empty()) return;
    file = canonicalPath(file);
    if (const auto existing = openIndex(file)) {
        activate(*existing);
        changeHistory({file}, true);
        return;
    }
    const auto* recovery = draftHistory(file);
    if (!recovery && insideTemporaryDirectory(file, draftDirectory)) {
        setStatus("Open temporary drafts from OniMD’s file history.");
        return;
    }
    std::string contents;
    if (!readMarkdown(file, contents)) {
        setStatus("Could not open the file.");
        return;
    }

    EditorTab opened;
    if (recovery) {
        opened.document.reset(std::move(contents));
        opened.untitledName = recovery->temporaryName;
        opened.temporaryPath = file;
        opened.recoveryWritten = true;
        opened.recoveredDraft = true;
    } else {
        opened.document.reset(std::move(contents), file);
        opened.lastSaved = opened.document.text;
    }
    if (tabs.size() == 1 && tab().document.path.empty() && tab().document.text.empty() &&
        tab().document.undoHistory.empty()) {
        tabs.front() = std::move(opened);
        activate(0);
    } else {
        tabs.push_back(std::move(opened));
        activate(tabs.size() - 1);
    }
    changeHistory({file}, true);
}

void App::openReference(ReferenceDoc reference)
{
    dismissSettings();
    const auto existing = std::find_if(tabs.begin(), tabs.end(), [reference](const EditorTab& entry) {
        return entry.referenceDoc == reference;
    });
    if (existing != tabs.end()) {
        activate(static_cast<std::size_t>(existing - tabs.begin()));
        return;
    }
    EditorTab entry;
    entry.referenceDoc = reference;
    switch (reference) {
    case ReferenceDoc::welcome:
        entry.untitledName = "Welcome.md";
        entry.document.reset(ReferenceText::welcome);
        break;
    case ReferenceDoc::shortcuts:
        entry.untitledName = "Shortcuts.md";
        entry.document.reset(ReferenceText::shortcuts);
        break;
    case ReferenceDoc::credits:
        entry.untitledName = "Credits & License.md";
        entry.document.reset(ReferenceText::credits);
        break;
    }
    entry.lastSaved = entry.document.text;
    tabs.push_back(std::move(entry));
    activate(tabs.size() - 1);
}

void App::newDocument()
{
    EditorTab fresh;
    fresh.untitledName = "Untitled " + std::to_string(nextUntitled++) + ".md";
    tabs.push_back(std::move(fresh));
    if (panel != Panel::files || !sidebar) showPanel(Panel::files);
    activate(tabs.size() - 1);
}

void App::confirmClearHistory()
{
    auto entries = closedHistory();
    if (entries.empty()) return;
    bool includeDrafts = false;
    const auto drafts = std::count_if(entries.begin(), entries.end(), [&](const auto& file) {
        return isTemporaryDraftPath(file, draftDirectory);
    });
    const auto savedCount = entries.size() - static_cast<std::size_t>(drafts);
    const auto message = savedCount == 0 ? std::string("There are only temporary drafts in closed history.") :
        std::to_string(savedCount) + (savedCount == 1 ? " saved file will leave this list.\n" : " saved files will leave this list.\n") +
        "Saved files stay on disk.";
    const auto toggle = "Include temporary drafts (" + std::to_string(drafts) + ")";
    if (chooseAction("Clear closed history", message, {"Cancel", "Clear history"}, 0,
                     drafts ? toggle.c_str() : nullptr, drafts ? &includeDrafts : nullptr) != 1) return;
    if (!includeDrafts) {
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto& file) {
            return isTemporaryDraftPath(file, draftDirectory);
        }), entries.end());
    }
    removeHistoryEntries(std::move(entries), includeDrafts);
}

#ifdef __SWITCH__
void App::showHbmenuFavorites()
{
    constexpr auto title = "Homebrew Menu favorites";
    const fs::path nro = "sdmc:/switch/OniMD/OniMD.nro";
    std::error_code error;
    if (!fs::is_regular_file(nro, error)) {
        chooseAction(title, "Copy OniMD.nro to /switch/OniMD/ on the SD card.\n"
                            "Then highlight OniMD in hbmenu and press X to favorite it.", {"OK"});
        return;
    }
    // hbmenu keeps an empty .<filename>.star file beside each favorite.
    const auto favorite = nro.parent_path() / ".OniMD.nro.star";
    if (fs::exists(favorite, error)) {
        chooseAction(title, "OniMD is already starred in the Homebrew Menu.\n"
                            "Press X on its hbmenu entry to remove the star.", {"OK"});
        return;
    }
    if (chooseAction(title, "Add OniMD to the starred entries in the Homebrew Menu.\n"
                            "The star appears the next time hbmenu opens.", {"Cancel", "Add favorite"}) != 1) return;
    std::ofstream marker(favorite, std::ios::app);
    marker.close();
    if (marker) setStatus("Added OniMD to Homebrew Menu favorites.");
    else chooseAction(title, "Could not save the favorite. Press X on OniMD in hbmenu.", {"OK"});
}
#endif

int App::chooseAction(const char* title, const std::string& message, const std::vector<const char*>& labels,
                      int primary, const char* toggleLabel, bool* toggle)
{
    enableGamepads();
    const auto& ink = palette();
    const int count = static_cast<int>(labels.size());
    const int first = toggle ? -1 : 0;
    const int lines = 1 + static_cast<int>(std::count(message.begin(), message.end(), '\n'));
    const int dividerY = 88 + (lines - 1) * 24 + (toggle ? 76 : 0);
    int selected = primary;
    bool mousePressed = false;
    stopDragging();
    for (;;) {
        draw(false);
        dimEditor();
        const int modalWidth = std::min(width - 32, 584);
        const int modalHeight = dividerY + 72;
        const SDL_Rect box{(width - modalWidth) / 2, (height - modalHeight) / 2, modalWidth, modalHeight};
        std::vector<SDL_Rect> buttons(labels.size());
        canvas.fill({box.x - 1, box.y - 1, box.w + 2, box.h + 2}, ink.border);
        canvas.fill(box, ink.panel);
        canvas.text(title, box.x + 20, box.y + 15, 20, ink.text, TTF_STYLE_BOLD);
        const auto close = drawPopupClose(box);
        const SDL_Rect messageClip{box.x + 16, box.y + 54, box.w - 32, lines * 24 + 8};
        SDL_RenderSetClipRect(canvas.renderer, &messageClip);
        std::string_view remaining = message;
        for (int line = 0; line < lines; ++line) {
            const auto next = remaining.find('\n');
            canvas.text(remaining.substr(0, next), messageClip.x, messageClip.y + line * 24, 16, ink.text);
            if (next != std::string_view::npos) remaining.remove_prefix(next + 1);
        }
        SDL_RenderSetClipRect(canvas.renderer, nullptr);
        const SDL_Rect toggleRect{box.x + 12, box.y + dividerY - 78, box.w - 24, touchTarget};
        if (toggle) {
            canvas.fill(toggleRect, selected == -1 ? ink.selection : hit(toggleRect) ? ink.hover : ink.background);
            const auto icon = *toggle ? PhosphorIcons::Icon::checkCircle : PhosphorIcons::Icon::circle;
            canvas.icon(icon, toggleRect.x + 20, toggleRect.y + touchTarget / 2, ink.indicator);
            canvas.text(toggleLabel, toggleRect.x + 40, toggleRect.y + 12, 16, ink.text);
            canvas.text("Selected drafts will be scheduled for deletion.", toggleRect.x + 12,
                        toggleRect.y + touchTarget + 1, 14, ink.muted);
        }
        canvas.fill({box.x + 16, box.y + dividerY, box.w - 32, 1}, ink.border);
        for (int i = 0; i < count; ++i) {
            const int cell = (box.w - 24) / count;
            const auto button = buttons[i] = {box.x + 12 + cell * i, box.y + dividerY + 12, cell - 4, touchTarget};
            canvas.fill(button, i == primary ? ink.selection : hit(button) ? ink.hover : ink.background);
            canvas.color(i == selected ? ink.indicator : ink.border);
            SDL_RenderDrawRect(canvas.renderer, &button);
            const auto* label = labels[i];
            canvas.text(label, button.x + (button.w - canvas.width(label, 15)) / 2, button.y + 12, 15, ink.text);
        }
        SDL_RenderPresent(canvas.renderer);
        SDL_Event event{};
        if (!waitForInput(event)) return -1;
        if (isCloseRequest(event)) { SDL_PushEvent(&event); return -1; }
        handleGamepadDevice(event);
        if (event.type == SDL_WINDOWEVENT && changesWindowGeometry(event.window.event)) resize();
        if (event.type == SDL_KEYDOWN || event.type == SDL_CONTROLLERBUTTONDOWN) {
            auto key = event.type == SDL_KEYDOWN ? event.key.keysym.sym : SDLK_UNKNOWN;
            if (event.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (event.cbutton.button) {
                case SDL_CONTROLLER_BUTTON_DPAD_LEFT: key = SDLK_LEFT; break;
                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: key = SDLK_RIGHT; break;
                case SDL_CONTROLLER_BUTTON_DPAD_UP: key = SDLK_UP; break;
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN: key = SDLK_DOWN; break;
                case SDL_CONTROLLER_BUTTON_A: key = SDLK_RETURN; break;
                case SDL_CONTROLLER_BUTTON_B: key = SDLK_ESCAPE; break;
                default: break;
                }
            }
            if (key == SDLK_ESCAPE) return -1;
            const bool confirm = key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_SPACE;
            if (confirm && (event.type != SDL_KEYDOWN || !event.key.repeat)) {
                if (selected == -1) *toggle = !*toggle;
                else return selected;
            }
            if (key == SDLK_UP && toggle) selected = -1;
            if (key == SDLK_DOWN && selected == -1) selected = primary;
            if (key == SDLK_TAB) {
                const int next = (event.key.keysym.mod & KMOD_SHIFT) ? selected - 1 : selected + 1;
                selected = next < first ? count - 1 : next >= count ? first : next;
            }
            if (key == SDLK_RIGHT && selected >= 0) selected = (selected + 1) % count;
            if (key == SDLK_LEFT && selected >= 0) selected = (selected + count - 1) % count;
        }
        if (event.type == SDL_MOUSEMOTION) {
            mouseX = event.motion.x;
            mouseY = event.motion.y;
        }
        if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT &&
            event.button.which != SDL_TOUCH_MOUSEID) mousePressed = true;
        const bool mouseReleased = event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_LEFT &&
                                   event.button.which != SDL_TOUCH_MOUSEID;
        if ((mouseReleased && mousePressed) || event.type == SDL_FINGERUP) {
            mousePressed = false;
            const SDL_Point point = event.type == SDL_FINGERUP
                ? SDL_Point{static_cast<int>(event.tfinger.x * width), static_cast<int>(event.tfinger.y * height)}
                : SDL_Point{event.button.x, event.button.y};
            if (SDL_PointInRect(&point, &close)) return -1;
            if (toggle && SDL_PointInRect(&point, &toggleRect)) {
                selected = -1;
                *toggle = !*toggle;
            }
            for (int i = 0; i < count; ++i) {
                if (SDL_PointInRect(&point, &buttons[i])) return i;
            }
        }
    }
}

void App::dimEditor()
{
    SDL_BlendMode blendMode{};
    SDL_GetRenderDrawBlendMode(canvas.renderer, &blendMode);
    SDL_SetRenderDrawBlendMode(canvas.renderer, SDL_BLENDMODE_BLEND);
    canvas.fill({0, 0, width, height}, {0, 0, 0, 105});
    SDL_SetRenderDrawBlendMode(canvas.renderer, blendMode);
}

SDL_Rect App::popupCloseRect(SDL_Rect box) const
{
    return {box.x + box.w - touchTarget - 4, box.y + 2, touchTarget, touchTarget};
}

SDL_Rect App::drawPopupClose(SDL_Rect box)
{
    const auto close = popupCloseRect(box);
    if (hit(close)) canvas.fill(close, palette().hover);
    canvas.icon(PhosphorIcons::Icon::close, close.x + close.w / 2, close.y + close.h / 2, palette().accent);
    return close;
}

std::string_view singleLine(std::string_view text)
{
    return text.substr(0, text.find_first_of("\r\n"));
}

void setFieldText(Document& field, std::string_view value)
{
    if (field.text != value) {
        field.replaceAt(0, field.text.size(), value, value.size());
    }
}

bool editField(Document& field, SDL_Keysym key)
{
    const bool command = (key.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
    const bool extend = (key.mod & KMOD_SHIFT) != 0;
    const auto left = [&]() { return command ? field.previousWord(field.cursor) : field.previous(field.cursor); };
    const auto right = [&]() { return command ? field.nextWord(field.cursor) : field.next(field.cursor); };
    if (command) {
        switch (key.sym) {
        case SDLK_a: field.move(0); field.move(field.text.size(), true); return true;
        case SDLK_z: if (extend) field.redo(); else field.undo(); return true;
        case SDLK_y: field.redo(); return true;
        case SDLK_c:
        case SDLK_x:
            if (field.hasSelection()) {
                SDL_SetClipboardText(std::string(field.selected()).c_str());
                if (key.sym == SDLK_x) field.replace("");
            }
            return true;
        case SDLK_v: {
            const std::unique_ptr<char, decltype(&SDL_free)> clipboard(SDL_GetClipboardText(), SDL_free);
            if (clipboard && *clipboard) field.replace(singleLine(clipboard.get()));
            return true;
        }
        default: break;
        }
    }
    switch (key.sym) {
    case SDLK_LEFT:
        field.move(!extend && field.hasSelection() ? field.selectionStart() : left(), extend);
        return true;
    case SDLK_RIGHT:
        field.move(!extend && field.hasSelection() ? field.selectionEnd() : right(), extend);
        return true;
    case SDLK_HOME: field.move(0, extend); return true;
    case SDLK_END: field.move(field.text.size(), extend); return true;
    case SDLK_BACKSPACE:
    case SDLK_DELETE: {
        const bool backwards = key.sym == SDLK_BACKSPACE;
        if (field.hasSelection()) field.replace("");
        else field.erase(backwards ? left() : field.cursor, backwards ? field.cursor : right(),
                         command ? Document::EditGroup::separate : backwards ? Document::EditGroup::backspace :
                         Document::EditGroup::deleteForward);
        return true;
    }
    default: return false;
    }
}

LineLayout fieldLayout(Canvas& canvas, const Document& field)
{
    LineLayout layout{canvas, field.text, 16, {}, 0, false, false, {}, {}};
    layout.add(0, field.text.size(), TTF_STYLE_NORMAL);
    return layout;
}

float fieldTextX(LineLayout& layout, SDL_Rect rect, const Document& field, bool focused)
{
    const auto reveal = focused ? layout.pixel(field.cursor) : layout.width;
    return rect.x + 8 - std::max(0.0f, reveal - rect.w + 16);
}

void drawDialogField(Canvas& canvas, const Palette& ink, SDL_Rect rect, const Document& field,
                     bool focused, Clock::time_point edited)
{
    const bool clipped = SDL_RenderIsClipEnabled(canvas.renderer) == SDL_TRUE;
    SDL_Rect previousClip{};
    SDL_Rect clip = rect;
    if (clipped) {
        SDL_RenderGetClipRect(canvas.renderer, &previousClip);
        if (!SDL_IntersectRect(&rect, &previousClip, &clip)) return;
    }
    auto layout = fieldLayout(canvas, field);
    const auto x = fieldTextX(layout, rect, field, focused);
    canvas.fill(rect, ink.background);
    canvas.color(focused ? ink.indicator : ink.border);
    SDL_RenderDrawRect(canvas.renderer, &rect);
    SDL_RenderSetClipRect(canvas.renderer, &clip);
    if (focused && field.hasSelection()) {
        const auto start = layout.pixel(field.selectionStart());
        const auto end = layout.pixel(field.selectionEnd());
        canvas.fill({static_cast<int>(x + start), rect.y + 9, static_cast<int>(std::ceil(end - start)), 29},
                    ink.selection);
    }
    for (const auto& span : layout.spans) {
        if (x + span.left + span.width >= rect.x && x + span.left < rect.x + rect.w) {
            canvas.text(span.visible(), x + span.left, rect.y + 12, 16, ink.text);
        }
    }
    if (focused) {
        const SDL_Rect caret{static_cast<int>(x + layout.pixel(field.cursor)), rect.y + 11, 2, 25};
        SDL_SetTextInputRect(&caret);
        const auto blink = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - edited);
        if (!field.hasSelection() && (blink.count() / 500) % 2 == 0) canvas.fill(caret, ink.indicator);
    }
    SDL_RenderSetClipRect(canvas.renderer, clipped ? &previousClip : nullptr);
}

void placeFieldCaret(Canvas& canvas, SDL_Rect rect, Document& field, int x, bool focused, bool selectAll)
{
    if (selectAll) {
        field.move(0);
        field.move(field.text.size(), true);
    } else {
        auto layout = fieldLayout(canvas, field);
        field.move(layout.position(x - fieldTextX(layout, rect, field, focused)));
    }
}

// Lays out the search query so the caret and clicks use the same advances as drawing.
LineLayout queryLayout(Canvas& canvas, std::string_view query)
{
    LineLayout layout{canvas, query, 16, {}, 0, false, false, {}, {}};
    layout.add(0, query.size(), TTF_STYLE_NORMAL);
    return layout;
}

// Where the query starts being drawn, keeping the caret inside the field.
float queryTextX(const LineLayout& layout, SDL_Rect rect, std::size_t caret, bool selected)
{
    const auto reveal = selected ? layout.width : layout.pixel(caret);
    return rect.x - std::max(0.0f, reveal - rect.w + 3);
}

SDL_Keysym dialogKey(const SDL_Event& event)
{
    if (event.type == SDL_KEYDOWN) return event.key.keysym;
    SDL_Keysym key{};
    switch (event.cbutton.button) {
    case SDL_CONTROLLER_BUTTON_A: key.sym = SDLK_RETURN; break;
    case SDL_CONTROLLER_BUTTON_B: key.sym = SDLK_ESCAPE; break;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: key.sym = SDLK_UP; break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: key.sym = SDLK_DOWN; break;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: key.sym = SDLK_LEFT; break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: key.sym = SDLK_RIGHT; break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: key.sym = SDLK_TAB; break;
    default: break;
    }
    return key;
}

#ifdef __SWITCH__
bool App::pollSwitchTouch(SDL_Event& event, bool foreground)
{
    if (!foreground) {
        switchFinger.reset();
        switchTouchSample.reset();
        touchTaps.reset();
        pendingFileTap.reset();
        if (touch) {
            touch.reset();
            stopDragging();
            mouseX = mouseY = -1;
        }
        return false;
    }

    // libnx returns the newest sample first. Replay unread samples so a release
    // and a second press between frames remain distinct even if the ID is reused.
    HidTouchScreenState states[17];
    const auto count = hidGetTouchScreenStates(states, std::size(states));
    if (count == 0) return false;
    for (auto index = switchTouchSample ? count : 1; index > 0; --index) {
        const auto& state = states[index - 1];
        if (switchTouchSample && state.sampling_number <= *switchTouchSample) continue;
        switchTouchSample = state.sampling_number;

        const HidTouchState* contact = nullptr;
        for (int i = 0; i < state.count; ++i) {
            const auto& candidate = state.touches[i];
            if (switchFinger ? candidate.finger_id != switchFinger->finger_id
                             : (candidate.attributes & HidTouchAttribute_End) != 0) continue;
            contact = &candidate;
            break;
        }

        Uint32 type;
        if (!switchFinger) {
            if (!contact) continue;
            type = SDL_FINGERDOWN;
        } else if (!contact || (contact->attributes & HidTouchAttribute_End)) {
            if (!contact) contact = &*switchFinger;
            type = SDL_FINGERUP;
        } else {
            if (contact->x == switchFinger->x && contact->y == switchFinger->y) continue;
            type = SDL_FINGERMOTION;
        }

        event = {};
        event.tfinger.type = type;
        event.tfinger.touchId = 1;
        event.tfinger.fingerId = contact->finger_id;
        // The digitizer uses 1280 by 720 handheld coordinates.
        event.tfinger.x = contact->x / 1280.0f;
        event.tfinger.y = contact->y / 720.0f;

        if (type == SDL_FINGERUP) switchFinger.reset();
        else switchFinger = *contact;
        return true;
    }
    return false;
}

bool App::pollNativeArrowRepeat(SDL_Event& event, Clock::time_point now)
{
    const auto* pressed = SDL_GetKeyboardState(nullptr);
    auto arrow = nativeArrow;
    if (arrow == SDL_SCANCODE_UNKNOWN || !pressed[arrow]) {
        arrow = pressed[SDL_SCANCODE_UP] ? SDL_SCANCODE_UP :
                pressed[SDL_SCANCODE_DOWN] ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UNKNOWN;
    }
    if (arrow != nativeArrow) {
        nativeArrow = arrow;
        nativeArrowRepeatAt = now + switchArrowRepeatDelay;
    }
    if (arrow == SDL_SCANCODE_UNKNOWN || now < nativeArrowRepeatAt) return false;

    event = {};
    event.key.type = SDL_KEYDOWN;
    event.key.state = SDL_PRESSED;
    event.key.repeat = 1;
    event.key.keysym.scancode = arrow;
    event.key.keysym.sym = arrow == SDL_SCANCODE_UP ? SDLK_UP : SDLK_DOWN;
    event.key.keysym.mod = SDL_GetModState();
    nativeArrowRepeatAt += switchArrowRepeatInterval;
    if (nativeArrowRepeatAt <= now) nativeArrowRepeatAt = now + switchArrowRepeatInterval;
    return true;
}
#endif

bool App::waitForInput(SDL_Event& event, int timeout, bool acceptKeyboard)
{
    if (!readInput(event, timeout, acceptKeyboard)) return false;
    const auto x = [&](int position) { return position * width / std::max(1, windowPixels.x); };
    const auto y = [&](int position) { return position * height / std::max(1, windowPixels.y); };
    if (event.type == SDL_MOUSEMOTION) {
        event.motion.x = x(event.motion.x);
        event.motion.y = y(event.motion.y);
    } else if (event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) {
        event.button.x = x(event.button.x);
        event.button.y = y(event.button.y);
    }
    return true;
}

bool App::readInput(SDL_Event& event, int timeout, bool acceptKeyboard)
{
#ifdef __SWITCH__
    const auto deadline = Clock::now() + std::chrono::milliseconds(std::max(timeout, 0));
    const auto nativeArrowEvent = [&] {
        // KeyboardTaco pushes its own repeat events without an SDL window ID.
        return event.type == SDL_KEYDOWN && event.key.windowID != 0 &&
               (event.key.keysym.sym == SDLK_UP || event.key.keysym.sym == SDLK_DOWN);
    };
    const auto useSdlEvent = [&] {
        if (!nativeArrowEvent()) return true;
        if (event.key.repeat) return false;
        if (acceptKeyboard) {
            nativeArrow = event.key.keysym.scancode;
            nativeArrowRepeatAt = Clock::now() + switchArrowRepeatDelay;
        }
        return true;
    };

    do {
        const auto focus = appletGetFocusState();
        const bool inFocus = focus == AppletFocusState_InFocus;
        const bool touchActive = focus != AppletFocusState_OutOfFocus && focus != AppletFocusState_Background;
        switchKeyboard.setForeground(inFocus);
        switchKeyboard.update(acceptKeyboard);
        if (!inFocus || !acceptKeyboard) nativeArrow = SDL_SCANCODE_UNKNOWN;
        while (SDL_PollEvent(&event)) {
            if (useSdlEvent()) return true;
        }
        if (pollSwitchTouch(event, touchActive)) return true;
        const auto now = Clock::now();
        if (inFocus && acceptKeyboard && pollNativeArrowRepeat(event, now)) return true;
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
        if (timeout >= 0 && remaining <= 0) return false;
        const int interval = switchKeyboard.waitMilliseconds();
        int delay = touchActive ? (interval < 0 ? 8 : std::min(8, interval)) : (interval < 0 ? 250 : interval);
        if (nativeArrow != SDL_SCANCODE_UNKNOWN) {
            const auto repeatWait = std::chrono::ceil<std::chrono::milliseconds>(nativeArrowRepeatAt - now);
            delay = std::clamp(static_cast<int>(repeatWait.count()), 1, delay);
        }
        const int wait = timeout < 0 ? delay : static_cast<int>(std::min<long long>(remaining, delay));
        if (SDL_WaitEventTimeout(&event, wait) && useSdlEvent()) return true;
    } while (true);
#else
    (void)acceptKeyboard;
    return (timeout < 0 ? SDL_WaitEvent(&event) : SDL_WaitEventTimeout(&event, timeout)) != 0;
#endif
}

bool App::waitForDialogInput(SDL_Event& event, bool blinking, Clock::time_point edited)
{
    if (!blinking) return waitForInput(event);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - edited);
    return waitForInput(event, 500 - static_cast<int>(elapsed.count() % 500));
}

std::optional<std::string> App::promptText(const char* title, std::string value, const char* acceptLabel)
{
    enableGamepads();
    stopDragging();
    if (touch) touch->phase = TouchPhase::handled;
    Document field;
    field.reset(std::move(value));
    field.move(field.text.size(), true);
    TouchTaps taps;
    auto edited = Clock::now();
    const auto& ink = palette();
    for (;;) {
        draw(false);
        dimEditor();
        const SDL_Rect box{(width - 490) / 2, (height - 180) / 2, 490, 180};
        const SDL_Rect input{box.x + 16, box.y + 52, box.w - 32, touchTarget};
        const SDL_Rect accept{box.x + box.w - 120, box.y + 116, 104, touchTarget};
        canvas.fill({box.x - 1, box.y - 1, box.w + 2, box.h + 2}, ink.border);
        canvas.fill(box, ink.panel);
        canvas.fill(accept, ink.selection);
        canvas.text(title, box.x + 16, box.y + 15, 19, ink.text);
        const auto close = drawPopupClose(box);
        canvas.text(acceptLabel, accept.x + (accept.w - canvas.width(acceptLabel, 16)) / 2,
                    accept.y + 12, 16, ink.text);
        drawDialogField(canvas, ink, input, field, true, edited);
        SDL_RenderPresent(canvas.renderer);
        SDL_Event event{};
        const bool blinking = !field.hasSelection();
        if (!waitForDialogInput(event, blinking, edited)) {
            if (blinking) continue;
            return {};
        }
        if (isCloseRequest(event)) {
            SDL_PushEvent(&event);
            return {};
        }
        handleGamepadDevice(event);
        if (event.type == SDL_WINDOWEVENT && changesWindowGeometry(event.window.event)) resize();
        if (event.type == SDL_KEYDOWN || event.type == SDL_CONTROLLERBUTTONDOWN) {
            const auto key = dialogKey(event);
            if (key.sym == SDLK_ESCAPE) return {};
            if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER) return field.text;
            if (editField(field, key)) edited = Clock::now();
        }
        if (event.type == SDL_TEXTINPUT) {
            field.replace(singleLine(event.text.text), Document::EditGroup::typing);
            edited = Clock::now();
        }
        if ((event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_LEFT) || event.type == SDL_FINGERUP) {
            const SDL_Point point = event.type == SDL_FINGERUP
                ? SDL_Point{static_cast<int>(event.tfinger.x * width), static_cast<int>(event.tfinger.y * height)}
                : SDL_Point{event.button.x, event.button.y};
            if (SDL_PointInRect(&point, &close)) return {};
            if (SDL_PointInRect(&point, &accept)) return field.text;
            if (SDL_PointInRect(&point, &input)) {
                edited = Clock::now();
                const bool doubleClick = event.type == SDL_FINGERUP ? taps.count(point, edited) > 1
                                                                   : event.button.clicks > 1;
                placeFieldCaret(canvas, input, field, point.x, true, doubleClick);
            } else {
                taps.reset();
            }
        }
    }
}

fs::path App::browsePath(bool folder, std::string_view suggested, const fs::path& startFolder)
{
    enableGamepads();
    const bool saving = !suggested.empty();
    const auto* title = saving ? "Save document" : folder ? "Open folder" : "Open file";
    std::error_code error;
    const auto defaultStart = saving && !document().path.empty() ? document().path.parent_path() : documentsDirectory();
    const auto& start = startFolder.empty() ? defaultStart : startFolder;
    auto current =
#ifdef __SWITCH__
        start;
#else
        fs::absolute(start, error);
#endif
    if (error) current = start;
    if (!fs::is_directory(current, error)) current = fs::current_path(error);
    std::vector<std::pair<fs::path, bool>> entries;
    int listScroll = 0;
    int selected = -1;
    TouchTaps taps;
    std::optional<TouchGesture> browserTouch;
    bool allFiles = false;
    Document address;
    address.reset(current.u8string());
    address.move(address.text.size());
    Document filename;
    auto suggestedName = fs::u8path(suggested).filename();
    if (saving && !suggestedName.has_extension()) suggestedName += ".md";
    filename.reset(suggestedName.u8string());
    const auto filenameStemEnd = [&] {
        return filename.text.size() - fs::u8path(filename.text).filename().extension().u8string().size();
    };
    if (saving) filename.move(filenameStemEnd(), true);
    Document* focused = saving ? &filename : nullptr;
    Document* lastFocused = focused;
    auto edited = Clock::now();
    const auto focusField = [&](Document* next) {
        if (focused && focused != next) focused->finishEditGroup();
        focused = next;
        if (next) lastFocused = next;
        edited = Clock::now();
    };
    const auto navigate = [&](const fs::path& path, bool updateAddress = true) {
        current = path;
        if (updateAddress) {
            setFieldText(address, current.u8string());
            address.finishEditGroup();
        }
        entries.clear();
        std::error_code scanError;
        for (fs::directory_iterator item(current, scanError), end; !scanError && item != end; item.increment(scanError)) {
            std::error_code typeError;
            const bool isFolder = item->is_directory(typeError);
            const auto& file = item->path();
            const bool supported = isMarkdownFile(file) || SDL_strcasecmp(file.extension().u8string().c_str(), ".txt") == 0;
            if (insideTemporaryDirectory(file, draftDirectory)) continue;
            if (isFolder || (!folder && (allFiles || supported) && item->is_regular_file(typeError))) {
                entries.emplace_back(item->path(), isFolder);
            }
        }
        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second : a.first < b.first;
        });
        listScroll = 0;
        selected = -1;
        taps.reset();
    };
    navigate(current);
    std::vector<fs::path> locations{current};
    std::size_t locationIndex = 0;
    const auto goTo = [&](const fs::path& path) {
        if (path == current) return;
        locations.resize(locationIndex + 1);
        locations.push_back(path);
        ++locationIndex;
        navigate(path);
    };
    stopDragging();
    const auto resolvePath = [&](std::string_view input) {
        const auto path = fs::u8path(input);
        return absolutePath(path) ? path : current / path;
    };

    for (;;) {
        draw(false);
        dimEditor();
        const int modalWidth = std::min(width - 32, 820);
        const int modalHeight = std::min(height - 24, 620);
        const SDL_Rect box{(width - modalWidth) / 2, (height - modalHeight) / 2, modalWidth, modalHeight};
        const auto& ink = palette();
        canvas.fill({box.x - 1, box.y - 1, box.w + 2, box.h + 2}, ink.border);
        canvas.fill(box, ink.panel);
        canvas.text(title, box.x + 16, box.y + 10, 20, ink.text, TTF_STYLE_BOLD);
        const auto close = drawPopupClose(box);
        constexpr std::array navIcons{PhosphorIcons::Icon::arrowLeft,
                                      PhosphorIcons::Icon::arrowRight, PhosphorIcons::Icon::arrowUp};
        auto parent = current.parent_path();
#ifdef __SWITCH__
        if (parent == "sdmc:") parent = "sdmc:/";
        if (parent == "romfs:") parent = "romfs:/";
#endif
        const std::array navEnabled{locationIndex > 0, locationIndex + 1 < locations.size(),
                                    !parent.empty() && parent != current};
        std::array<SDL_Rect, navIcons.size()> nav{};
        for (std::size_t i = 0; i < nav.size(); ++i) {
            const auto button = nav[i] = {box.x + 12 + static_cast<int>(i) * (touchTarget + 4), box.y + 53, touchTarget, touchTarget};
            canvas.fill(button, navEnabled[i] && hit(button) ? ink.hover : ink.background);
            canvas.icon(navIcons[i], button.x + button.w / 2, button.y + button.h / 2,
                        navEnabled[i] ? ink.text : ink.muted);
        }
        const SDL_Rect newFolder{box.x + box.w - 12 - touchTarget, box.y + 53, touchTarget, touchTarget};
        if (saving) {
            canvas.fill(newFolder, hit(newFolder) ? ink.hover : ink.background);
            canvas.icon(PhosphorIcons::Icon::folderPlus, newFolder.x + newFolder.w / 2,
                        newFolder.y + newFolder.h / 2, ink.accent);
        }
        const int addressX = nav.back().x + nav.back().w + 4;
        const int addressEnd = saving ? newFolder.x - 4 : box.x + box.w - 12;
        const SDL_Rect go{addressEnd - touchTarget, box.y + 53, touchTarget, touchTarget};
        const SDL_Rect location{addressX, box.y + 53, go.x - addressX - 4, touchTarget};
        drawDialogField(canvas, ink, location, address, focused == &address, edited);
        canvas.fill(go, hit(go) ? ink.hover : ink.background);
        canvas.icon(PhosphorIcons::Icon::keyReturn, go.x + go.w / 2, go.y + go.h / 2, ink.accent);

        const int listTop = box.y + 131;
        const int footerHeight = folder ? 62 : 114;
        const int listBottom = box.y + box.h - footerHeight;
        const int visible = std::max(1, (listBottom - listTop) / touchTarget);
        const SDL_Rect list{box.x + 12, listTop, box.w - 24, visible * touchTarget};
        canvas.fill(list, ink.background);
        canvas.text("Name", list.x + 10, list.y - 25, 14, ink.muted);
        const int maxScroll = std::max(0, static_cast<int>(entries.size()) - visible) * touchTarget;
        listScroll = std::clamp(listScroll, 0, maxScroll);
        for (int i = listScroll / touchTarget; i < static_cast<int>(entries.size()); ++i) {
            const SDL_Rect row{list.x, list.y + i * touchTarget - listScroll, list.w, touchTarget};
            SDL_Rect clip{};
            if (!SDL_IntersectRect(&row, &list, &clip)) break;
            SDL_RenderSetClipRect(canvas.renderer, &clip);
            if (selected == i || hit(clip)) canvas.fill(row, selected == i ? ink.selection : ink.hover);
            canvas.icon(entries[i].second ? PhosphorIcons::Icon::folder : PhosphorIcons::Icon::list,
                        row.x + 20, row.y + row.h / 2, ink.accent);
            canvas.text(entries[i].first.filename().u8string(), row.x + 40, row.y + 12, 16, ink.text);
            SDL_RenderSetClipRect(canvas.renderer, nullptr);
        }
        const SDL_Rect nameField{box.x + 112, box.y + box.h - 109, box.w - 124, touchTarget};
        const SDL_Rect accept{box.x + box.w - 138, box.y + box.h - 55, 126, touchTarget};
        const SDL_Rect type{box.x + 12, accept.y, 196, touchTarget};
        if (!folder) {
            canvas.text("File name", box.x + 12, nameField.y + 12, 15, ink.text);
            drawDialogField(canvas, ink, nameField, filename, focused == &filename, edited);
            canvas.fill(type, hit(type) ? ink.hover : ink.background);
            canvas.text(allFiles ? "All files" : "Markdown and text", type.x + 10, type.y + 13, 15, ink.text);
            canvas.icon(PhosphorIcons::Icon::down, type.x + type.w - 19, type.y + type.h / 2, ink.muted);
        }
        if (maxScroll > 0) {
            const int thumb = std::max(14, list.h * visible / static_cast<int>(entries.size()));
            const int offset = static_cast<int>((list.h - thumb) * (listScroll / static_cast<double>(maxScroll)));
            canvas.fill({list.x + list.w - 4, list.y + offset, 3, thumb}, ink.muted);
        }
        const auto* label = saving ? "Save" : folder ? "Select folder" : "Open";
        canvas.fill(accept, ink.selection);
        canvas.text(label, accept.x + (accept.w - canvas.width(label, 16)) / 2, accept.y + 12, 16, ink.text);
        SDL_RenderPresent(canvas.renderer);
        SDL_Event event{};
        const bool blinking = focused && !focused->hasSelection();
        if (!waitForDialogInput(event, blinking, edited)) {
            if (blinking) continue;
            return {};
        }
        if (isCloseRequest(event)) { SDL_PushEvent(&event); return {}; }
        handleGamepadDevice(event);
        if (event.type == SDL_WINDOWEVENT && changesWindowGeometry(event.window.event)) resize();
        if (event.type == SDL_MOUSEMOTION) { mouseX = event.motion.x; mouseY = event.motion.y; }
        if (event.type == SDL_MOUSEWHEEL && event.wheel.which != SDL_TOUCH_MOUSEID) {
            listScroll -= event.wheel.y * 3 * touchTarget;
            taps.reset();
        }
        if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            browserTouch.reset();
            taps.reset();
        }
        int touchClicks = 0;
        if (isFingerEvent(event.type)) {
            const auto& finger = event.tfinger;
            const auto point = fingerPoint(finger);
            if (event.type == SDL_FINGERDOWN) {
                if (!browserTouch) {
                    const auto area = SDL_PointInRect(&point, &list) ? ScrollArea::sidebar : ScrollArea::none;
                    browserTouch = TouchGesture{finger.touchId, finger.fingerId, point, point, Clock::now(), area, false};
                }
                continue;
            }
            if (!browserTouch || browserTouch->device != finger.touchId || browserTouch->finger != finger.fingerId) continue;
            auto& gesture = *browserTouch;
            if (gesture.phase == TouchPhase::pending && touchDistance(point, gesture.start) >= touchSlop) {
                gesture.phase = TouchPhase::scrolling;
                taps.reset();
            }
            if (gesture.phase == TouchPhase::scrolling && gesture.area == ScrollArea::sidebar) {
                listScroll = std::clamp(listScroll + gesture.last.y - point.y, 0, maxScroll);
                gesture.last = point;
            }
            if (event.type != SDL_FINGERUP) continue;
            if (gesture.phase == TouchPhase::pending) touchClicks = taps.count(point, Clock::now());
            browserTouch.reset();
            if (!touchClicks) continue;
        }
        int action = -1;
        int row = -1;
        bool activateRow = false;
        if (event.type == SDL_TEXTINPUT && focused) {
            focused->replace(singleLine(event.text.text), Document::EditGroup::typing);
            if (focused == &filename) selected = -1;
            edited = Clock::now();
        }
        if (event.type == SDL_KEYDOWN || event.type == SDL_CONTROLLERBUTTONDOWN) {
            const auto key = dialogKey(event);
            if (key.sym == SDLK_ESCAPE) return {};
            const bool command = (key.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
            if (command && key.sym == SDLK_l) {
                focusField(&address);
                address.move(0);
                address.move(address.text.size(), true);
                continue;
            }
            if (key.sym == SDLK_TAB) {
                focusField(focused == &address && !folder ? &filename : &address);
                focused->move(0);
                focused->move(saving && focused == &filename ? filenameStemEnd() : focused->text.size(), true);
                continue;
            }
            if (command && (key.sym == SDLK_z || key.sym == SDLK_y) && !focused && lastFocused) {
                focusField(lastFocused);
            }
            if (focused && editField(*focused, key)) {
                if (focused == &filename) selected = -1;
                edited = Clock::now();
                continue;
            }
            if (key.sym == SDLK_BACKSPACE) action = 0;
            if (key.sym == SDLK_PAGEUP) action = 1;
            if (key.sym == SDLK_PAGEDOWN) action = 2;
            if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER) {
                if (focused == &address) action = 3;
                else if (selected >= 0 && !focused && (!folder || entries[selected].second)) {
                    row = selected;
                    activateRow = true;
                } else action = 5;
            }
            if ((key.sym == SDLK_UP || key.sym == SDLK_DOWN) && !entries.empty()) {
                selected = std::clamp(selected + (key.sym == SDLK_UP ? -1 : 1), 0, static_cast<int>(entries.size()) - 1);
                listScroll = std::clamp(listScroll, std::max(0, selected - visible + 1) * touchTarget,
                                        selected * touchTarget);
                focusField(nullptr);
                if (!entries[selected].second) {
                    setFieldText(filename, entries[selected].first.filename().u8string());
                    lastFocused = &filename;
                }
            }
        }
        if ((event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_LEFT) || event.type == SDL_FINGERUP) {
            const SDL_Point point = event.type == SDL_FINGERUP ? fingerPoint(event.tfinger)
                : SDL_Point{event.button.x, event.button.y};
            if (SDL_PointInRect(&point, &close)) return {};
            if (SDL_PointInRect(&point, &nav[0]) && navEnabled[0]) navigate(locations[--locationIndex]);
            if (SDL_PointInRect(&point, &nav[1]) && navEnabled[1]) navigate(locations[++locationIndex]);
            if (SDL_PointInRect(&point, &nav[2])) action = 0;
            const bool doubleClick = event.type == SDL_FINGERUP ? touchClicks > 1 : event.button.clicks > 1;
            if (SDL_PointInRect(&point, &go)) action = 3;
            if (SDL_PointInRect(&point, &location)) {
                placeFieldCaret(canvas, location, address, point.x, focused == &address, doubleClick);
                focusField(&address);
            }
            if (saving && SDL_PointInRect(&point, &newFolder)) action = 6;
            if (SDL_PointInRect(&point, &accept)) action = 5;
            if (!folder && SDL_PointInRect(&point, &type)) {
                allFiles = !allFiles;
                navigate(current, false);
            }
            if (!folder && SDL_PointInRect(&point, &nameField)) {
                const auto stemEnd = saving ? filenameStemEnd() : filename.text.size();
                const bool stemSelected = filename.hasSelection() &&
                    filename.selectionStart() == 0 && filename.selectionEnd() == stemEnd;
                if (saving && !doubleClick && (focused != &filename || stemSelected)) {
                    filename.move(stemEnd);
                } else {
                    placeFieldCaret(canvas, nameField, filename, point.x, focused == &filename, doubleClick);
                }
                focusField(&filename);
            }
            if (SDL_PointInRect(&point, &list)) {
                row = (listScroll + point.y - listTop) / touchTarget;
                activateRow = doubleClick;
            }
        }
        if (row >= 0 && row < static_cast<int>(entries.size())) {
            const auto entry = entries[row];
            if (entry.second && (activateRow || event.type == SDL_FINGERUP)) goTo(entry.first);
            else {
                selected = row;
                focusField(nullptr);
                if (!entry.second) {
                    setFieldText(filename, entry.first.filename().u8string());
                    lastFocused = &filename;
                    if (activateRow) action = 5;
                }
            }
        }
        if (action == 0 && navEnabled[2]) goTo(parent);
        if (action == 1) listScroll -= list.h;
        if (action == 2) listScroll += list.h;
        if (action == 6) {
            const auto name = promptText("New folder", "", "Create");
            if (!name || name->empty()) continue;
            const auto leaf = fs::u8path(*name);
            if (leaf.filename() != leaf || *name == "." || *name == ".." ||
                name->find_first_of("\\/:*?\"<>|") != std::string::npos) {
                chooseAction("New folder", "Enter a valid folder name.", {"OK"});
                continue;
            }
            const auto target = current / leaf;
            std::error_code createError;
            if (fs::create_directory(target, createError)) goTo(target);
            else chooseAction("New folder", createError ? "Could not create the folder." :
                              "A folder with that name already exists.", {"OK"});
        }
        if (action == 5 && folder && selected >= 0 && entries[selected].second) return entries[selected].first;
        if (action == 3 || action == 5) {
            if (action == 5 && !focused && selected >= 0 && entries[selected].second) {
                goTo(entries[selected].first);
                continue;
            }
            const auto locationPath = resolvePath(address.text);
            std::error_code pathError;
            if (action == 3) {
                if (fs::is_directory(locationPath, pathError)) {
                    goTo(locationPath);
                    focusField(folder ? nullptr : &filename);
                } else if (!folder && fs::is_regular_file(locationPath, pathError)) {
                    return locationPath;
                } else {
                    chooseAction(title, "That path does not exist.", {"OK"});
                }
                continue;
            }
            if (!fs::is_directory(locationPath, pathError)) {
                chooseAction(title, "Enter a valid folder path.", {"OK"});
                continue;
            }
            if (folder) return locationPath;
            if (filename.text.empty()) {
                focusField(&filename);
                continue;
            }
            const auto leaf = fs::u8path(filename.text);
            if (leaf.filename() != leaf || filename.text == "." || filename.text == "..") {
                chooseAction(title, "Enter a file name or use the address field to change folders.", {"OK"});
                continue;
            }
            const auto path = locationPath / leaf;
            if (saving || fs::is_regular_file(path, pathError)) return path;
            chooseAction(title, "That file does not exist.", {"OK"});
        }
    }
}

#ifdef _WIN32
std::optional<fs::path> App::nativeFileDialog(bool folder, std::string_view suggested, const fs::path& startFolder)
{
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    std::array<wchar_t, 32768> selected{};
    const bool saving = !suggested.empty();
    auto filename = fs::u8path(suggested).filename();
    const bool useSaveFolder = saving && !startFolder.empty();
    // An absolute filename takes precedence over the dialog's remembered Windows folder.
    if (useSaveFolder) filename = startFolder / filename;
    const auto filenameText = filename.wstring();
    std::copy_n(filenameText.begin(), std::min(filenameText.size(), selected.size() - 1), selected.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window && SDL_GetWindowWMInfo(window, &info) ? info.info.win.window : nullptr;
    const auto defaultStart = document().path.empty() ? documentsDirectory() : document().path.parent_path();
    const auto& start = startFolder.empty() ? defaultStart : startFolder;
    if (folder) {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return {};
        const auto result = [&]() -> std::optional<fs::path> {
            IFileOpenDialog* rawDialog = nullptr;
            if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_IFileOpenDialog, reinterpret_cast<void**>(&rawDialog)))) return {};
            const auto release = [](IUnknown* object) { object->Release(); };
            const std::unique_ptr<IFileOpenDialog, decltype(release)> picker(rawDialog, release);
            FILEOPENDIALOGOPTIONS options{};
            if (FAILED(picker->GetOptions(&options)) ||
                FAILED(picker->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM))) return {};
            picker->SetTitle(L"Open folder");
            IShellItem* initial = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_IShellItem,
                                                      reinterpret_cast<void**>(&initial)))) {
                if (startFolder.empty()) picker->SetDefaultFolder(initial);
                else picker->SetFolder(initial);
                initial->Release();
            }
            const auto shown = picker->Show(dialog.hwndOwner);
            if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return fs::path{};
            if (FAILED(shown)) return {};
            IShellItem* rawFolder = nullptr;
            if (FAILED(picker->GetResult(&rawFolder))) return {};
            const std::unique_ptr<IShellItem, decltype(release)> item(rawFolder, release);
            PWSTR rawPath = nullptr;
            if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath))) return {};
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(rawPath, CoTaskMemFree);
            return fs::path(path.get());
        }();
        CoUninitialize();
        return result;
    }
    dialog.lpstrFilter = L"Markdown (*.md;*.markdown)\0*.md;*.markdown\0Text files (*.txt)\0*.txt\0All files\0*.*\0";
    dialog.lpstrFile = selected.data();
    dialog.nMaxFile = static_cast<DWORD>(selected.size());
    dialog.lpstrInitialDir = useSaveFolder ? nullptr : start.c_str();
    dialog.lpstrDefExt = L"md";
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                   (saving ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (saving ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) return fs::path(selected.data());
    if (CommDlgExtendedError() == 0) return fs::path{};
    return {};
}
#endif

fs::path App::saveLocation(std::string_view suggested)
{
    std::error_code error;
    std::string storedDirectory;
    fs::path start;
    if (readMarkdown(lastSaveDirectoryPath(), storedDirectory)) start = fs::u8path(storedDirectory);
    if (!absolutePath(start) || !fs::is_directory(start, error)) {
        start = document().path.parent_path();
        if (!fs::is_directory(start, error)) {
            start = documentsDirectory();
            fs::create_directories(start, error);
        }
    }
#ifdef _WIN32
    if (systemFileDialogs) {
        if (const auto path = nativeFileDialog(false, suggested, start)) return *path;
    }
#endif
    auto target = browsePath(false, suggested, start);
    if (target.empty()) return {};
    const bool exists = fs::exists(target, error);
    if (error || (exists && !fs::is_regular_file(target, error))) {
        chooseAction("Save document", "Choose a valid file path.", {"OK"});
        return {};
    }
    if (exists && !samePath(target, document().path) &&
        chooseAction("Replace file?", "A file with this name already exists.", {"Cancel", "Replace"}) != 1) return {};
    return target;
}

void App::openDialog()
{
    const auto choice = chooseAction("Open", "Open a file or add a folder’s Markdown files to file history.",
                                     {"Open Folder", "Open File"}, 1);
    if (choice < 0) return;
    const bool folder = choice == 0;
    std::optional<fs::path> selectedPath;
#ifdef _WIN32
    if (systemFileDialogs) selectedPath = nativeFileDialog(folder);
#endif
    if (!selectedPath) selectedPath = browsePath(folder);
    const auto& path = *selectedPath;
    if (path.empty()) return;
    if (folder) importFolder(path);
    else open(path);
}

void App::openPath(const fs::path& path)
{
    std::error_code error;
    if (fs::is_directory(path, error)) importFolder(path);
    else open(path);
}

void App::importFolder(const fs::path& folder)
{
    std::vector<fs::path> targets;
    std::error_code error;
    fs::directory_iterator root(folder, error);
    if (error) {
        setStatus("Could not open the folder.");
        return;
    }
    fs::recursive_directory_iterator item(folder, fs::directory_options::skip_permission_denied, error), end;
    bool incomplete = static_cast<bool>(error);
    while (item != end) {
        std::error_code typeError;
        if (isMarkdownFile(item->path()) && item->is_regular_file(typeError)) {
            const auto file = canonicalPath(item->path());
            if (!insideTemporaryDirectory(file, draftDirectory)) targets.push_back(file);
        }
        incomplete |= static_cast<bool>(typeError);
        item.increment(error);
        if (error) {
            incomplete = true;
            break;
        }
    }

    std::sort(targets.begin(), targets.end());
    targets.erase(std::unique(targets.begin(), targets.end(), samePath), targets.end());
    if (targets.empty()) {
        setStatus(incomplete ? "Could not scan the entire folder." : "No Markdown files found.");
        return;
    }
    if (!changeHistory(targets, true)) return;
    if (panel != Panel::files || !sidebar) showPanel(Panel::files);
    setStatus("Added to history: " + std::to_string(targets.size()) +
             (targets.size() == 1 ? " Markdown file." : " Markdown files."));
    if (incomplete) status += " Some entries could not be read.";
}

void App::newSavedDocument()
{
    const auto target = saveLocation("Untitled " + std::to_string(nextUntitled) + ".md");
    if (target.empty()) return;
    const auto previous = activeTab;
    newDocument();
    if (saveManually(target)) return;
    auto error = std::move(status);
    removeTab(activeTab);
    activate(previous);
    setStatus(std::move(error));
}

std::optional<std::size_t> App::renameRowIndex(const std::vector<FileRow>& rows) const
{
    if (!inlineRename || inlineRename->inTitle) return {};
    const auto& target = inlineRename->row;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (target.refersTo(rows[i])) return i;
    }
    return {};
}

std::string_view App::fileRowStatus(const FileRow& row) const
{
    if (!row.tab) return draftHistory(row.file) ? "Temporary" : "";
    const auto& entry = tabs[*row.tab];
    if (entry.referenceDoc) return "Read-only";
    if (entry.recoveryWritten) return "Temporary";
    return entry.document.path.empty() ? "Unsaved" : "";
}

int App::fileRowStatusX(std::string_view label)
{
    return panelWidth() - 60 - static_cast<int>(std::ceil(canvas.width(label, 12)));
}

SDL_Rect App::renameFieldRect(std::size_t index, const FileRow& row)
{
    return {14, fileListTop + static_cast<int>(index) * rowHeight - panelScroll + 4,
            fileRowStatusX(fileRowStatus(row)) - 20, touchTarget};
}

void App::startRename(const FileRow& row, bool inTitle)
{
    if (row.tab && tabs[*row.tab].referenceDoc) return;
    if (!inTitle) {
        if (focusMode) toggleFocusMode();
        if (panel != Panel::files || !sidebar) showPanel(Panel::files);
    }
    searchFocused = false;
    const auto path = row.tab ? tabs[*row.tab].document.path : row.file;
    const auto* draft = draftHistory(path);
    const auto name = draft ? draft->temporaryName : row.tab ? tabs[*row.tab].name() : path.filename().u8string();
    inlineRename.emplace();
    inlineRename->row = row;
    inlineRename->inTitle = inTitle;
    inlineRename->field.reset(displayFileName(fs::u8path(name)));
    inlineRename->field.move(inlineRename->field.text.size(), true);
    if (inTitle) return;

    const auto rows = fileRows();
    if (const auto index = renameRowIndex(rows)) {
        enableGamepads();
        const auto top = static_cast<int>(*index) * rowHeight;
        const int space = std::max(rowHeight, height - fileListBottomMargin - fileListTop - newDocumentRowHeight);
        panelScroll = std::clamp(panelScroll, std::max(0, top + rowHeight - space), top);
    } else {
        inlineRename.reset();
    }
}

bool App::commitRename()
{
    if (!inlineRename) return true;
    if (!applyRename(inlineRename->row, inlineRename->field.text)) return false;
    inlineRename.reset();
    panelScroll = std::min(panelScroll, sidebarScrollLimit());
    return true;
}

bool App::applyRename(const FileRow& row, std::string_view name)
{
    if (row.tab && tabs[*row.tab].referenceDoc) return false;
    const auto path = row.tab ? tabs[*row.tab].document.path : row.file;
    const auto* draft = draftHistory(path);
    const auto originalName = draft ? fs::u8path(draft->temporaryName) :
        path.empty() ? fs::u8path(tabs[*row.tab].untitledName) : path.filename();
    if (name == displayFileName(originalName)) return true;
    auto filename = fs::u8path(name);
    if (name.empty() || filename.filename() != filename || name == "." || name == ".." ||
        name.find_first_of("\\/:*?\"<>|") != std::string_view::npos) {
        setStatus("Enter a valid file name.");
        return false;
    }
    if (isMarkdownFile(originalName)) {
        if (isMarkdownFile(filename)) filename = filename.stem();
        filename += originalName.extension();
    } else if (!filename.has_extension()) {
        filename += originalName.extension();
    }
    if (filename == originalName) return true;
    if (draft) return changeHistory({path}, true, filename.u8string());
    if (path.empty()) {
        auto& entry = tabs[*row.tab];
        if (!entry.temporaryPath.empty() && !changeHistory({entry.temporaryPath}, true, filename.u8string())) return false;
        entry.untitledName = filename.u8string();
        return true;
    }
    const auto target = path.parent_path() / filename;
    std::error_code error;
    const bool sameFile = samePath(path, target);
    if (!sameFile && (openIndex(target) || fs::exists(target, error))) {
        setStatus("That file name is already in use.");
        return false;
    }
    if (!error) fs::rename(path, target, error);
    if (error) {
        setStatus("Could not rename the file.");
        return false;
    }
    markdownBackups.renamed(path, target);
    if (row.tab) {
        auto& entry = tabs[*row.tab];
        entry.document.path = target;
        if (!entry.temporaryPath.empty()) changeHistory({entry.temporaryPath}, true, filename.u8string());
    }
    if (!sameFile) changeHistory({path}, false);
    changeHistory({target}, true);
    selectedHistory.reset();
    return true;
}

bool App::keepTemporaryDraft(std::size_t index)
{
    return !tabs[index].dirty() || writeTemporaryDraft(index);
}

bool App::isCloseRequest(const SDL_Event& event) const
{
    return event.type == SDL_QUIT ||
           (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE &&
            event.window.windowID == SDL_GetWindowID(window));
}

bool App::closeAll(bool quitting)
{
    bool keptDraft = false;
    bool storedAll = true;
    for (std::size_t index = 0; index < tabs.size(); ++index) {
        keptDraft = keptDraft || tabs[index].dirty();
        if (!keepTemporaryDraft(index)) storedAll = false;
    }
    if (!storedAll) return false;
    inlineRename.reset();
    if (quitting) {
        markdownBackups.discardAfterCleanExit();
    } else {
        tabs.erase(tabs.begin() + 1, tabs.end());
        activeTab = 0;
        removeTab(0);
        if (keptDraft) setStatus("Kept unsaved changes as temporary drafts.");
    }
    return true;
}

void App::closeTab(std::size_t index)
{
    const bool keptDraft = tabs[index].dirty();
    if (!keepTemporaryDraft(index)) return;
    removeTab(index);
    if (keptDraft) setStatus("Kept as a temporary draft.");
}

void App::removeTab(std::size_t index)
{
    inlineRename.reset();
    stopDragging();
    const auto current = activeTab;
    tabs.erase(tabs.begin() + index);
    if (tabs.empty()) {
        tabs.emplace_back();
        tabs.front().untitledName = "Untitled " + std::to_string(nextUntitled++) + ".md";
    }
    const auto next = index < current ? current - 1 : std::min(current, tabs.size() - 1);
    activate(next);
}

constexpr std::array colorRoles{ThemeColor::background, ThemeColor::text, ThemeColor::highlight};
constexpr std::array colorKeys{"background", "text", "highlight"};
constexpr std::array autosaveIntervals{0s, 5s, 15s, 30s, 60s, 300s};
constexpr std::array autosaveLabels{"After typing", "5 seconds", "15 seconds", "30 seconds", "1 minute", "5 minutes"};
constexpr std::array modeKeys{"auto", "light", "dark", "latte", "solarized", "gacki", "custom"};
constexpr std::array modeLabels{"Automatic", "Light", "Dark", "Catppuccin Latte", "Solarized Light", "Gacki", "Custom"};

int App::dropdownCount(SettingsRow row) const
{
    if (row == fontSetting) return static_cast<int>(bundledFontCount + customFonts.size());
    return static_cast<int>(row == themeSetting ? modeLabels.size() : autosaveLabels.size());
}

std::string_view App::dropdownLabel(SettingsRow row, int index) const
{
    if (row == fontSetting) {
        const auto font = static_cast<std::size_t>(index);
        if (font < bundledFontCount) return editorFonts[font].label;
        return customFonts[font - bundledFontCount].label;
    }
    return row == themeSetting ? modeLabels[index] : autosaveLabels[index];
}

void App::refreshCustomFonts()
{
    customFonts.clear();
    const auto directory = customFontsDirectory();
    if (directory.empty()) return;

    std::error_code error;
    for (fs::directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error)) {
        const auto& file = entry->path();
        std::error_code fileError;
        if (!isEditorFontFile(file) || !entry->is_regular_file(fileError)) continue;
        auto filename = file.filename().u8string();
        if (filename.find_first_of("\r\n") != std::string::npos) continue;
        customFonts.push_back({"custom:" + filename, file.stem().u8string(), file});
    }
    std::sort(customFonts.begin(), customFonts.end(), [](const auto& left, const auto& right) {
        return left.key < right.key;
    });
}

void App::showCustomFontsFolder()
{
    const auto directory = customFontsDirectory();
    std::error_code error;
    if (!directory.empty()) fs::create_directories(directory, error);
    if (directory.empty() || error || !openFontDirectory(directory)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Could not open font folder",
                                 "OniMD could not open the folder for custom fonts.", window);
    }
}

int App::editorFontIndex(std::string_view key) const
{
    for (std::size_t i = 0; i < bundledFontCount; ++i) {
        if (key == editorFonts[i].key) return static_cast<int>(i);
    }
    for (std::size_t i = 0; i < customFonts.size(); ++i) {
        if (key == customFonts[i].key) return static_cast<int>(bundledFontCount + i);
    }
    return -1;
}

bool App::applyEditorFont(int index)
{
    if (index < 0 || index >= dropdownCount(fontSetting)) return false;
    const auto font = static_cast<std::size_t>(index);
    const auto* bundled = font < bundledFontCount ? &editorFonts[font] : nullptr;
    const auto path = bundled ? bundledFolder("fonts") / bundled->filename
                              : customFonts[font - bundledFontCount].file;
    Canvas next(canvas.renderer, path, bundled ? bundled->sizeScale : 1.f,
                bundled ? bundled->baselineScale : 0.f);
    if (!next.font(fontSize(0))) return false;

    editorTypeface.emplace(std::move(next));
    editorFontKey = bundled ? bundled->key : customFonts[font - bundledFontCount].key;
    editorLineScale = bundled ? bundled->lineScale : 0.f;
    editorFontOverride = false;
    lineTops.clear();
    for (auto& editor : tabs) {
        editor.caretAtWrapEnd = false;
        editor.desiredColumn.reset();
    }
    revealCursor = true;
    return true;
}

void App::loadSettings()
{
    std::ifstream input(settingsPath());
    std::string line;
    bool legacyPalette = true;
    bool oldSettings = true;
    while (std::getline(input, line)) {
        const auto separator = line.find('=');
        if (separator == std::string::npos) continue;
        const auto key = std::string_view(line).substr(0, separator);
        const auto value = std::string_view(line).substr(separator + 1);
#ifdef _WIN32
        if (key == "file_dialogs") systemFileDialogs = value == "system";
#endif
        if (key == "autosave_interval") {
            for (std::size_t i = 0; i < autosaveIntervals.size(); ++i) {
                if (value == std::to_string(autosaveIntervals[i].count())) autosaveChoice = i;
            }
        } else if (key == "editor_font") {
            const int index = editorFontIndex(value);
            if (index >= 0) applyEditorFont(index);
        } else if (key == "heading_weight") {
            boldHeadings = value == "bold";
        } else if (key == "ui_scale") {
            largerUi = value == "125";
        } else if (key == "editor_scrollbar") {
            showScrollbar = value != "off";
        } else if (key == "outline_counts") {
            showCounts = value != "off";
        } else if (key == "show_history") {
            showHistory = value == "on";
        } else if (key == "minimal_top_bar") {
            minimalTopBar = value == "on";
        } else if (key == "sidebar_visible") {
            sidebar = value == "on";
        } else if (key == "sidebar_panel") {
            for (std::size_t i = 0; i < sidebarPanelKeys.size(); ++i) {
                if (value == sidebarPanelKeys[i]) panel = static_cast<Panel>(i);
            }
        } else if (key == "editor_mode") {
            mode = value == "edit" ? Mode::edit : Mode::live;
        } else if (key == "editor_zoom") {
            int storedZoom = 0;
            const auto end = value.data() + value.size();
            const auto result = std::from_chars(value.data(), end, storedZoom);
            if (result.ec == std::errc{} && result.ptr == end &&
                storedZoom >= minZoom && storedZoom <= maxZoom) zoom = storedZoom;
        } else if (key == "editor_width") {
            if (value == "0") fullEditorWidth = true;
            else if (const auto storedWidth = parseEditorWidth(value)) editorWidth = *storedWidth;
        } else if (key == "editor_full_width") {
            fullEditorWidth = value == "on";
        } else if (key == "writing_language") {
            for (std::size_t i = 0; i < writingLanguageKeys.size(); ++i) {
                if (value == writingLanguageKeys[i]) writingLanguage = static_cast<WritingLanguage>(i);
            }
        } else if (key == "writing_folder") {
            writingFolder = fs::u8path(value);
        } else if (key == "writing_view") {
            for (std::size_t i = 0; i < writingViewKeys.size(); ++i) {
                if (value == writingViewKeys[i]) writingView = static_cast<WritingView>(i);
            }
        } else if (key == "palette_version") {
            legacyPalette = value == "1";
            oldSettings = value != "3";
        } else if (key == "theme") {
            if (value == "macchiato") themeMode = ThemeMode::latte;
            for (std::size_t i = 0; i < modeKeys.size(); ++i) {
                if (value == modeKeys[i]) themeMode = static_cast<ThemeMode>(i);
            }
        } else if (const auto rgb = parseHexColor(value)) {
            for (std::size_t i = 0; i < colorRoles.size(); ++i) {
                if (key == std::string("light.") + colorKeys[i]) lightColors[colorRoles[i]] = *rgb;
                else if (key == std::string("dark.") + colorKeys[i]) darkColors[colorRoles[i]] = *rgb;
                else if (key == std::string("custom.") + colorKeys[i]) customColors[colorRoles[i]] = *rgb;
            }
        }
    }
    if (legacyPalette) {
        updateLegacyDefaultColors(lightColors, true);
        updateLegacyDefaultColors(darkColors, false);
    }
    systemLight = systemUsesLightTheme();
    if (oldSettings) {
        customColors = lightTheme() ? lightColors : darkColors;
        const auto defaults = defaultColors(lightTheme());
        for (const auto role : colorRoles) {
            if (colorHex(customColors[role]) != colorHex(defaults[role])) themeMode = ThemeMode::custom;
        }
    }
    updateTheme();
}

bool App::saveSettings()
{
    const auto file = settingsPath();
    if (file.empty()) {
        setStatus("Could not store settings.");
        return false;
    }
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    std::ofstream output(file, std::ios::trunc);
#ifdef _WIN32
    output << "file_dialogs=" << (systemFileDialogs ? "system" : "custom") << '\n';
#endif
    output << "autosave_interval=" << autosaveIntervals[autosaveChoice].count() << '\n';
    output << "editor_font=" << editorFontKey << '\n';
    output << "heading_weight=" << (boldHeadings ? "bold" : "regular") << '\n';
    output << "ui_scale=" << (largerUi ? 125 : 100) << '\n';
    output << "editor_scrollbar=" << (showScrollbar ? "on" : "off") << '\n';
    output << "palette_version=3\n";
    output << "outline_counts=" << (showCounts ? "on" : "off") << '\n';
    output << "show_history=" << (showHistory ? "on" : "off") << '\n';
    output << "minimal_top_bar=" << (minimalTopBar ? "on" : "off") << '\n';
    const auto savedPanel = panel == Panel::search ? panelBeforeSearch : panel;
    const bool savedSidebar = panel == Panel::search ? sidebarBeforeSearch : sidebar;
    output << "sidebar_visible=" << (savedSidebar ? "on" : "off") << '\n';
    output << "sidebar_panel=" << sidebarPanelKeys[static_cast<std::size_t>(savedPanel)] << '\n';
    output << "editor_mode=" << (mode == Mode::edit ? "edit" : "live") << '\n';
    output << "editor_width=" << editorWidth << '\n';
    output << "editor_full_width=" << (fullEditorWidth ? "on" : "off") << '\n';
    output << "editor_zoom=" << zoom << '\n';
    output << "writing_language=" << writingLanguageKeys[static_cast<std::size_t>(writingLanguage)] << '\n';
    output << "writing_folder=" << writingFolder.u8string() << '\n';
    output << "writing_view=" << writingViewKeys[static_cast<std::size_t>(writingView)] << '\n';
    output << "theme=" << modeKeys[static_cast<std::size_t>(themeMode)] << '\n';
    for (std::size_t i = 0; i < colorRoles.size(); ++i) {
        output << "custom." << colorKeys[i] << '=' << colorHex(customColors[colorRoles[i]]) << '\n';
    }
    output.close();
    if (error || !output) {
        setStatus("Could not store settings.");
        return false;
    }
    return true;
}

void App::resetToDefaults()
{
    if (chooseAction("Reset to Default", "Temporary files and recovery drafts will be permanently deleted.",
                     {"Cancel", "Reset to Default"}) != 1) return;

    std::error_code cleanupError;
    if (!draftDirectory.empty()) {
        const auto root = fs::weakly_canonical(draftDirectory, cleanupError);
        if (!cleanupError && (!absolutePath(draftDirectory) || !samePath(root, draftDirectory))) {
            cleanupError = std::make_error_code(std::errc::operation_not_permitted);
        }
        // Keep the directory so legacy TacoMD profiles continue using the same location.
        if (!cleanupError && fs::exists(root, cleanupError)) {
            std::vector<fs::path> temporaryEntries;
            for (fs::directory_iterator item(root, cleanupError), end;
                 !cleanupError && item != end; item.increment(cleanupError)) {
                temporaryEntries.push_back(item->path());
            }
            for (const auto& file : temporaryEntries) {
                if (cleanupError) break;
                fs::remove_all(file, cleanupError);
            }
        }
        loadHistory(true);
        const auto now = Clock::now();
        for (auto& entry : tabs) {
            std::error_code error;
            if (!entry.temporaryPath.empty() && !fs::exists(entry.temporaryPath, error) && !error) {
                entry.temporaryPath.clear();
                entry.recoveryWritten = false;
                entry.retryRecoveryAt = {};
            }
            if (entry.document.path.empty() && entry.dirty() && !entry.recoveryWritten) {
                entry.firstEdit.reset();
                entry.edited(now);
            }
        }
        clearedHistory.erase(std::remove_if(clearedHistory.begin(), clearedHistory.end(), [&](const fs::path& file) {
            std::error_code error;
            return isTemporaryDraftPath(file, draftDirectory) && !fs::exists(file, error) && !error;
        }), clearedHistory.end());
        if (clearedHistory.empty()) undoHistoryFirst = false;
        removedDrafts.clear();
    }

    if (cleanupError) {
        setStatus("Reset canceled because some temporary files could not be deleted.");
        return;
    }

    dismissSettings();
    closeSearch();
    panel = Panel::files;
    panelScroll = 0;
    sidebar = false;
    selectedHistory.reset();
    focusMode = false;
    minimalTopBar = false;
    themeMode = ThemeMode::automatic;
    lightColors = defaultColors(true);
    darkColors = defaultColors(false);
    customColors = defaultColors(false);
    showCounts = true;
    showHistory = false;
    boldHeadings = false;
    showScrollbar = true;
    largerUi = defaultLargerUi;
    syncViewport(true);
#ifdef _WIN32
    systemFileDialogs = false;
#endif
    autosaveChoice = 0;
    mode = Mode::live;
    zoom = defaultZoom;
    wheelZoomRemainder = 0;
    editorWidth = defaultEditorWidth;
    fullEditorWidth = true;
    writingLanguage = WritingLanguage::all;
    writingView = WritingView::synonyms;
    writingFolder.clear();
    writingDictionary.reset();
    translationDictionary.reset();
    spellingDictionary.reset();
    writing = {};
    applyEditorFont(0);
    updateTheme(true);
    const bool fullscreenError = isFullscreen() && SDL_SetWindowFullscreen(window, 0) != 0;
    resize();
    if (!saveSettings()) return;
    if (fullscreenError) setStatus("Settings reset. Could not exit fullscreen mode.");
    else setStatus("Settings reset to default.");
}

void App::updateTheme(bool refreshSystem)
{
    if (refreshSystem) systemLight = systemUsesLightTheme();
    auto seeds = themeColors();
    if (colorInput) {
        if (const auto color = parseHexColor(colorDraft)) seeds[*colorInput] = *color;
    }
    colors = makePalette(seeds);
#ifdef _WIN32
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (window && SDL_GetWindowWMInfo(window, &info)) {
        const auto background = colors.background;
        const auto foreground = colors.muted;
        const COLORREF caption = RGB(background.r, background.g, background.b);
        const COLORREF text = RGB(foreground.r, foreground.g, foreground.b);
        DwmSetWindowAttribute(info.info.win.window, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(info.info.win.window, DWMWA_TEXT_COLOR, &text, sizeof(text));
    }
#endif
}


const SettingsPageLayout& App::settingsLayout() const
{
    return settingsPages[static_cast<std::size_t>(settingsPage)];
}

int App::settingsContentHeight() const
{
    const auto& layout = settingsLayout();
    const int count = settingsDropdown ? dropdownCount(*settingsDropdown)
                                      : static_cast<int>(layout.end - layout.first);
    return settingsRowTop + count * touchTarget + 8;
}

SDL_Rect App::settingsRect() const
{
    const int top = topHeight + 8;
    constexpr int popupWidth = 412;
    return {width - popupWidth - 12, top, popupWidth, std::min(settingsContentHeight(), height - top - 8)};
}

SDL_Rect App::settingsBackRect() const
{
    const auto popup = settingsRect();
    return {popup.x + 4, popup.y + 2, touchTarget, touchTarget};
}

SDL_Rect App::dropdownMenu() const
{
    const auto popup = settingsRect();
    return {popup.x + 12, popup.y + settingsRowTop, popup.w - 24, popup.h - settingsRowTop - 8};
}

int App::dropdownSelection(SettingsRow row) const
{
    if (row == fontSetting) return editorFontOverride ? -1 : editorFontIndex(editorFontKey);
    return row == themeSetting ? static_cast<int>(themeMode) : static_cast<int>(autosaveChoice);
}

void App::closeSettingsDropdown()
{
    settingsDropdown.reset();
    settingsScroll = std::min(settingsScroll, settingsScrollLimit());
}

void App::chooseDropdownOption(int index)
{
    const auto row = *settingsDropdown;
    closeSettingsDropdown();
    if (row == themeSetting) {
        changeMode(static_cast<ThemeMode>(index));
    } else if (row == fontSetting) {
        if (!applyEditorFont(index)) {
            const auto* message = static_cast<std::size_t>(index) < bundledFontCount
                ? "Check that the fonts folder is beside the OniMD executable."
                : "Check that the file is a valid TrueType or OpenType font.";
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Could not load editor font",
                                     message, window);
            return;
        }
        saveSettings();
    } else {
        autosaveChoice = index;
        saveSettings();
    }
}

SDL_Rect App::settingsRow(std::size_t index) const
{
    const auto popup = settingsRect();
    const int offset = static_cast<int>(index - settingsLayout().first) * touchTarget;
    return {popup.x + 12, popup.y + settingsRowTop + offset - settingsScroll, popup.w - 24, touchTarget};
}

SDL_Rect App::fontFolderButton() const
{
    const auto row = settingsRow(fontSetting);
    return {row.x + row.w - touchTarget, row.y + 3, touchTarget, row.h - 6};
}

int App::settingsScrollLimit() const
{
    return std::max(0, settingsContentHeight() - settingsRect().h);
}

SDL_Rect App::hexField(std::size_t index) const
{
    const auto row = settingsRow(colorSettings + index);
    return {row.x + row.w - 150, row.y + 9, 91, row.h - 18};
}

SDL_Rect App::swatch(std::size_t index) const
{
    const auto row = settingsRow(colorSettings + index);
    return {row.x + row.w - touchTarget, row.y, touchTarget, touchTarget};
}

SDL_Rect App::editorWidthField() const
{
    const auto row = settingsRow(editorWidthSetting);
    return {row.x + row.w - 181, row.y + 9, 122, row.h - 18};
}

SDL_Rect App::editorWidthToggle() const
{
    const auto row = settingsRow(editorWidthSetting);
    return {row.x + row.w - touchTarget, row.y, touchTarget, row.h};
}

void App::setEditorWidth(int width, bool full)
{
    if (editorWidth == width && fullEditorWidth == full) return;
    editorWidth = width;
    fullEditorWidth = full;
    tab().desiredColumn.reset();
    revealCursor = true;
    saveSettings();
}

void App::finishEditorWidth(bool save)
{
    if (!editorWidthInput) return;
    const auto value = save ? parseEditorWidth(editorWidthInput->text) : std::nullopt;
    editorWidthInput.reset();
    tab().desiredColumn.reset();
    revealCursor = true;
    if (value) setEditorWidth(*value, false);
}

void App::inputEditorWidth(std::string_view input)
{
    if (!editorWidthInput || input.empty() || input.find_first_not_of("0123456789") != std::string_view::npos) return;
    auto& field = *editorWidthInput;
    if (field.text.size() - field.selected().size() + input.size() > 9) return;
    field.replace(input, Document::EditGroup::typing);
    tab().desiredColumn.reset();
    revealCursor = true;
}

void App::changeMode(ThemeMode mode)
{
    finishColor(true);
    themeMode = mode;
    updateTheme(true);
    saveSettings();
}

void App::setCustomColor(ThemeColor role, SDL_Color value)
{
    customColors = themeColors();
    customColors[role] = value;
    themeMode = ThemeMode::custom;
    updateTheme();
    saveSettings();
}

void App::selectColor(ThemeColor role)
{
    finishColor(true);
    colorInput = role;
    colorDraft = colorHex(themeColors()[role]);
    colorSelected = true;
}

void App::finishColor(bool save)
{
    if (!colorInput) return;
    const auto role = *colorInput;
    const auto rgb = save ? parseHexColor(colorDraft) : std::nullopt;
    colorInput.reset();
    colorSelected = false;
    colorPicker = false;
    if (rgb && colorHex(themeColors()[role]) != colorHex(*rgb)) {
        setCustomColor(role, *rgb);
    }
    updateTheme();
}

void App::inputColor(std::string_view input)
{
    if (!colorInput) return;
    if (colorSelected) colorDraft = "#";
    colorSelected = false;
    for (char c : input) {
        if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')) {
            if (colorDraft.size() < 7) colorDraft += c;
        }
    }
    updateTheme();
}


std::string_view App::settingsLabel(SettingsRow row) const
{
    switch (row) {
    case themeCategory: return settingsPages[static_cast<std::size_t>(SettingsPage::theme)].title;
    case editorCategory: return settingsPages[static_cast<std::size_t>(SettingsPage::editor)].title;
    case filesCategory: return "Files & recovery";
    case fontSetting: return "Editor font";
    case headingWeightSetting: return boldHeadings ? "Heading weight: Bold" : "Heading weight: Regular";
    case uiScaleSetting: return largerUi ? "UI scale: 125%" : "UI scale: 100%";
    case scrollbarSetting: return showScrollbar ? "Editor scrollbar: On" : "Editor scrollbar: Off";
    case editorWidthSetting: return "Editor width";
    case themeSetting: return "Theme";
    case minimalTopBarSetting: return minimalTopBar ? "Minimal TopBar: On" : "Minimal TopBar: Off";
    case countsSetting: return showCounts ? "Count words and characters: On" : "Count words and characters: Off";
    case resetColorsSetting: return "Reset colors";
    case autosaveSetting: return "Autosave interval";
    case filesSetting:
        return showHistory ? "Sidebar files: Show file history" : "Sidebar files: Show only open files";
    case fileDialogSetting:
#ifdef _WIN32
        if (systemFileDialogs) return "File dialog: System default";
#endif
        return "File dialog: OniMD file explorer";
    case welcomeSetting: return "Welcome";
#ifdef __SWITCH__
    case keyboardSetting: return "Keyboard";
    case hbmenuFavoritesSetting: return "Homebrew Menu favorites";
#endif
    case focusSetting: return focusMode ? "Exit focus mode" : "Enter focus mode";
    case fullscreenSetting:
        if (!fullscreenAvailable) return "Fullscreen unavailable";
        return isFullscreen() ? "Exit fullscreen" : "Enter fullscreen";
    case shortcutsSetting: return "Shortcuts";
    case creditsSetting: return "Credits & license";
    case versionSetting: return "Version " ONIMD_APP_VERSION;
    case resetDefaultsSetting: return "Reset to Default";
    default: return {};
    }
}

int& App::activeSettingsScroll()
{
    return settingsDropdown ? dropdownScroll : settingsScroll;
}

void App::showSettingsPage(SettingsPage page)
{
    settings = true;
    settingsPage = page;
    settingsDropdown.reset();
    settingsFocus.reset();
    dropdownFocus.reset();
    settingsScroll = 0;
    dropdownScroll = 0;
}

void App::dismissSettings()
{
    finishEditorWidth(true);
    finishColor(!colorPicker);
    settings = false;
    settingsDropdown.reset();
    settingsFocus.reset();
}

void App::revealSettingsRow(int index)
{
    const int available = std::max(touchTarget, settingsRect().h - settingsRowTop - 8);
    auto& scroll = activeSettingsScroll();
    scroll = std::clamp(scroll, std::max(0, (index + 1) * touchTarget - available), index * touchTarget);
}

void App::activateSettingsRow(SettingsRow row)
{
    if (!fullscreenAvailable && row == fullscreenSetting) return;
    if (row == resetDefaultsSetting) {
        resetToDefaults();
        return;
    }
    if (row != editorWidthSetting) finishEditorWidth(true);
    finishColor(true);
    switch (row) {
    case themeCategory: showSettingsPage(SettingsPage::theme); break;
    case editorCategory: showSettingsPage(SettingsPage::editor); break;
    case filesCategory: showSettingsPage(SettingsPage::files); break;
    case fontSetting:
        refreshCustomFonts();
        if (!editorFontOverride && editorFontIndex(editorFontKey) < 0) applyEditorFont(0);
        [[fallthrough]];
    case themeSetting:
    case autosaveSetting:
        settingsDropdown = row;
        dropdownFocus.reset();
        dropdownScroll = 0;
        revealSettingsRow(std::max(0, dropdownSelection(row)));
        break;
    case editorWidthSetting:
        if (!editorWidthInput) {
            editorWidthInput.emplace();
            editorWidthInput->reset(std::to_string(editorWidth));
            editorWidthInput->move(editorWidthInput->text.size(), true);
        }
        break;
    case resetColorsSetting:
        if (themeMode == ThemeMode::custom) customColors = defaultColors(systemLight);
        updateTheme();
        saveSettings();
        break;
    case minimalTopBarSetting: toggleMinimalTopBar(); break;
    case headingWeightSetting:
        boldHeadings = !boldHeadings;
        lineTops.clear();
        revealCursor = true;
        saveSettings();
        break;
    case uiScaleSetting:
        largerUi = !largerUi;
        resize();
        saveSettings();
        break;
    case scrollbarSetting:
        showScrollbar = !showScrollbar;
        saveSettings();
        break;
    case countsSetting:
        showCounts = !showCounts;
        panelScroll = std::min(panelScroll, sidebarScrollLimit());
        saveSettings();
        break;
    case filesSetting:
        showHistory = !showHistory;
        selectedHistory.reset();
        panelScroll = std::min(panelScroll, sidebarScrollLimit());
        saveSettings();
        break;
#ifdef _WIN32
    case fileDialogSetting:
        systemFileDialogs = !systemFileDialogs;
        saveSettings();
        break;
#endif
    case welcomeSetting: openReference(ReferenceDoc::welcome); break;
#ifdef __SWITCH__
    case keyboardSetting: showKeyboardDialog(); break;
    case hbmenuFavoritesSetting: showHbmenuFavorites(); break;
#endif
    case focusSetting: toggleFocusMode(); break;
    case fullscreenSetting:
        dismissSettings();
        toggleFullscreen();
        break;
    case shortcutsSetting: openReference(ReferenceDoc::shortcuts); break;
    case creditsSetting: openReference(ReferenceDoc::credits); break;
    case versionSetting:
        if (SDL_OpenURL("https://github.com/Kaio20/OniMD") != 0)
            setStatus("Visit github.com/Kaio20/OniMD to open the project on GitHub.");
        break;
    default:
        if (row >= colorSettings && row < resetColorsSetting) selectColor(colorRoles[row - colorSettings]);
        break;
    }
}



#ifdef __SWITCH__
std::string fitSettingsLabel(Canvas& canvas, std::string_view text, int size, int style, float width);

void App::showKeyboardDialog()
{
    using Activity = SwitchKeyboard::Activity;
    using Prompt = SwitchKeyboard::Prompt;
    enum class Button { connect, scan, address, device, confirm, setup, back };

    dismissSettings();
    enableGamepads();
    stopDragging();
    if (touch) touch->phase = TouchPhase::handled;
    switchKeyboard.suspendKeys();
    bool closeWhenConnected = switchKeyboard.activity() == Activity::connecting;
    bool installed = false;
    int selected = 0;
    for (;;) {
        const auto activity = switchKeyboard.activity();
        if (closeWhenConnected && switchKeyboard.connectionCompleted()) break;

        std::string message = switchKeyboard.message();
        std::vector<std::pair<Button, std::string>> buttons;
        if (activity == Activity::pairing && (switchKeyboard.prompt() == Prompt::number ||
                                              switchKeyboard.prompt() == Prompt::legacyPin)) {
            char code[7];
            std::snprintf(code, sizeof code, switchKeyboard.prompt() == Prompt::legacyPin ? "%04d" : "%06d",
                          switchKeyboard.passkey());
            message = std::string("Type ") + code + " on the K380 and press Enter.";
        }
        if (activity == Activity::pairing && switchKeyboard.prompt() == Prompt::confirm)
            buttons.emplace_back(Button::confirm, "Confirm pairing");
        if (activity == Activity::scanning && !switchKeyboard.devices().empty()) {
            message = "Select your keyboard.";
            for (const auto& device : switchKeyboard.devices())
                buttons.emplace_back(Button::device, device.name);
        }
        if (activity == Activity::idle) {
            if (installed) {
                message = "Restart into the selected emuMMC profile, then open OniMD.";
            } else if (!switchKeyboard.available()) {
                message = switchKeyboard.inputProblem();
                if (switchKeyboard.needsSetup()) buttons.emplace_back(Button::setup, "Set up KeyboardTaco");
            } else {
                if (message.empty()) {
                    message = switchKeyboard.connected() ? "K380 connected." :
                              switchKeyboard.address() ? "Wake the K380 to connect." : "Pair a Logitech K380.";
                }
                for (const auto& device : switchKeyboard.devices())
                    buttons.emplace_back(Button::device, device.name);
                if (switchKeyboard.address() && !switchKeyboard.connected())
                    buttons.emplace_back(Button::connect, "Connect");
                buttons.emplace_back(Button::scan, "Pair a keyboard");
                buttons.emplace_back(Button::address, "Enter Bluetooth address");
                if (!switchKeyboard.canChangeAddress() || !switchKeyboard.hasServiceManagerInput())
                    buttons.emplace_back(Button::setup, "Update KeyboardTaco");
            }
        }
        buttons.emplace_back(Button::back, activity == Activity::idle ? "Back" : "Cancel");
        selected = std::clamp(selected, 0, static_cast<int>(buttons.size()) - 1);

        draw(false);
        dimEditor();
        const auto& ink = palette();
        const int modalWidth = std::min(width - 32, 504);
        const int modalHeight = 99 + static_cast<int>(buttons.size()) * 48;
        const SDL_Rect box{(width - modalWidth) / 2, (height - modalHeight) / 2, modalWidth, modalHeight};
        canvas.fill({box.x - 1, box.y - 1, box.w + 2, box.h + 2}, ink.border);
        canvas.fill(box, ink.panel);
        canvas.text("Bluetooth keyboard", box.x + 16, box.y + 13, 20, ink.text, TTF_STYLE_BOLD);
        const auto close = drawPopupClose(box);
        const SDL_Rect messageArea{box.x + 16, box.y + 53, box.w - 32, 27};
        SDL_RenderSetClipRect(canvas.renderer, &messageArea);
        canvas.text(message, messageArea.x, messageArea.y, 16, ink.text);
        SDL_RenderSetClipRect(canvas.renderer, nullptr);

        std::vector<SDL_Rect> rows;
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            const SDL_Rect row{box.x + 12, box.y + 87 + static_cast<int>(i) * 48, box.w - 24, 44};
            rows.push_back(row);
            canvas.fill(row, static_cast<int>(i) == selected ? ink.selection : ink.background);
            const auto label = fitSettingsLabel(canvas, buttons[i].second, 16, TTF_STYLE_NORMAL, row.w - 24);
            canvas.text(label, row.x + 12, row.y + 10, 16, ink.text);
        }
        SDL_RenderPresent(canvas.renderer);
        SDL_Event event{};
        if (!waitForInput(event, 70, false)) continue;
        if (isCloseRequest(event)) {
            SDL_PushEvent(&event);
            break;
        }
        handleGamepadDevice(event);
        if (event.type == SDL_WINDOWEVENT && changesWindowGeometry(event.window.event)) resize();
        if (event.type == SDL_MOUSEMOTION) { mouseX = event.motion.x; mouseY = event.motion.y; }

        int chosen = -1;
        if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_KEYDOWN) {
            const auto key = dialogKey(event).sym;
            if (key == SDLK_ESCAPE) break;
            if (key == SDLK_UP) selected = std::max(0, selected - 1);
            if (key == SDLK_DOWN) selected = std::min(static_cast<int>(buttons.size()) - 1, selected + 1);
            if (key == SDLK_RETURN || key == SDLK_KP_ENTER) chosen = selected;
        }
        if (event.type == SDL_FINGERUP || (event.type == SDL_MOUSEBUTTONUP &&
            event.button.button == SDL_BUTTON_LEFT && event.button.which != SDL_TOUCH_MOUSEID)) {
            const SDL_Point point = event.type == SDL_FINGERUP ?
                SDL_Point{static_cast<int>(event.tfinger.x * width), static_cast<int>(event.tfinger.y * height)} :
                SDL_Point{event.button.x, event.button.y};
            if (SDL_PointInRect(&point, &close)) break;
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (SDL_PointInRect(&point, &rows[i])) chosen = static_cast<int>(i);
            }
        }
        if (chosen < 0 || activity != switchKeyboard.activity()) continue;
        switch (buttons[chosen].first) {
        case Button::back:
            switchKeyboard.cancel();
            return;
        case Button::connect:
            closeWhenConnected = true;
            switchKeyboard.reconnect();
            break;
        case Button::scan:
            closeWhenConnected = false;
            switchKeyboard.scanForKeyboards();
            break;
        case Button::device:
            if (static_cast<std::size_t>(chosen) >= switchKeyboard.devices().size()) break;
            closeWhenConnected = true;
            switchKeyboard.pair(switchKeyboard.devices()[chosen].address);
            break;
        case Button::confirm:
            switchKeyboard.confirm();
            break;
        case Button::address: {
            SwkbdConfig keyboard{};
            if (R_FAILED(swkbdCreate(&keyboard, 0))) break;
            swkbdConfigMakePresetDefault(&keyboard);
            swkbdConfigSetHeaderText(&keyboard, "K380 Bluetooth address");
            swkbdConfigSetGuideText(&keyboard, "02:11:22:33:44:55");
            swkbdConfigSetStringLenMax(&keyboard, 17);
            char address[24]{};
            const auto result = swkbdShow(&keyboard, address, sizeof address);
            swkbdClose(&keyboard);
            if (R_SUCCEEDED(result)) {
                if (const auto value = k380_parse_address(address, SDL_strlen(address))) {
                    closeWhenConnected = true;
                    switchKeyboard.pair(value);
                } else {
                    chooseAction("Bluetooth address", "Enter a 12-digit hexadecimal address.", {"OK"});
                }
            }
            break;
        }
        case Button::setup: {
            KtSetupPlan plan{};
            if (const auto* error = ktSetupPlan(&plan)) {
                chooseAction("KeyboardTaco setup", error, {"OK"});
            } else if (!plan.boot_changes) {
                installed = true;
            } else {
                const auto detail = std::string("Install for ") + plan.profile.name + "? The console must restart.";
                if (chooseAction("KeyboardTaco setup", detail, {"Install", "Cancel"}) == 0) {
                    if (const auto* error = ktSetupInstall(&plan))
                        chooseAction("KeyboardTaco setup", error, {"OK"});
                    else installed = true;
                }
            }
            break;
        }
        }
        selected = 0;
    }
    switchKeyboard.cancel();
}
#endif

void App::settingsKey(SDL_Keysym key)
{
    const bool command = (key.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
    if (colorPicker) {
        if (key.sym == SDLK_ESCAPE) finishColor(false);
        else if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER) chooseSwatch(colorChoice);
        else if (key.sym == SDLK_LEFT) colorChoice = std::max(0, colorChoice - 1);
        else if (key.sym == SDLK_RIGHT) colorChoice = std::min(23, colorChoice + 1);
        else if (key.sym == SDLK_UP) colorChoice = std::max(0, colorChoice - 6);
        else if (key.sym == SDLK_DOWN) colorChoice = std::min(23, colorChoice + 6);
        return;
    }
    if (settingsDropdown) {
        const int index = dropdownFocus.value_or(std::max(0, dropdownSelection(*settingsDropdown)));
        const int last = dropdownCount(*settingsDropdown) - 1;
        switch (key.sym) {
        case SDLK_ESCAPE: closeSettingsDropdown(); return;
        case SDLK_SPACE:
        case SDLK_RETURN:
        case SDLK_KP_ENTER: chooseDropdownOption(index); return;
        case SDLK_UP: dropdownFocus = std::max(0, index - 1); break;
        case SDLK_DOWN: dropdownFocus = std::min(last, index + 1); break;
        case SDLK_HOME: dropdownFocus = 0; break;
        case SDLK_END: dropdownFocus = last; break;
        default: return;
        }
        revealSettingsRow(*dropdownFocus);
        return;
    }
    if (editorWidthInput) {
        if (key.sym == SDLK_ESCAPE) finishEditorWidth(false);
        else if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER || key.sym == SDLK_TAB) {
            if (parseEditorWidth(editorWidthInput->text)) finishEditorWidth(true);
        } else if (command && key.sym == SDLK_v) {
            const std::unique_ptr<char, decltype(&SDL_free)> clipboard(SDL_GetClipboardText(), SDL_free);
            if (clipboard) inputEditorWidth(clipboard.get());
        } else if (editField(*editorWidthInput, key)) {
            tab().desiredColumn.reset();
            revealCursor = true;
        }
        return;
    }
    if (key.sym == SDLK_ESCAPE) {
        if (colorInput) finishColor(false);
        else if (settingsPage == SettingsPage::root || settingsPage == SettingsPage::onigiri) dismissSettings();
        else showSettingsPage(SettingsPage::root);
        return;
    }
    if (colorInput) {
        if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER || key.sym == SDLK_TAB) {
            if (!parseHexColor(colorDraft)) return;
            const auto next = (static_cast<std::size_t>(*colorInput) + ((key.mod & KMOD_SHIFT) ? 2 : 1)) % colorRoles.size();
            finishColor(true);
            if (key.sym == SDLK_TAB) {
                selectColor(colorRoles[next]);
                revealSettingsRow(static_cast<int>(colorSettings + next - settingsLayout().first));
            }
        } else if (key.sym == SDLK_BACKSPACE) {
            if (colorSelected) colorDraft = "#";
            else if (colorDraft.size() > 1) colorDraft.pop_back();
            colorSelected = false;
            updateTheme();
        } else if (command && key.sym == SDLK_a) {
            colorSelected = true;
        } else if (command && key.sym == SDLK_v) {
            const std::unique_ptr<char, decltype(&SDL_free)> clipboard(SDL_GetClipboardText(), SDL_free);
            if (clipboard) inputColor(clipboard.get());
        }
        return;
    }

    const auto& layout = settingsLayout();
    if (key.sym == SDLK_RIGHT && (settingsFocus == fontSetting ||
                                 (!settingsFocus && layout.first == fontSetting))) {
        showCustomFontsFolder();
    } else if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER || key.sym == SDLK_SPACE) {
        activateSettingsRow(settingsFocus.value_or(layout.first));
    } else if (key.sym == SDLK_UP || key.sym == SDLK_DOWN || key.sym == SDLK_TAB) {
        const int direction = key.sym == SDLK_UP || (key.sym == SDLK_TAB && (key.mod & KMOD_SHIFT)) ? -1 : 1;
        const int count = static_cast<int>(layout.end - layout.first);
        const int index = settingsFocus ? static_cast<int>(*settingsFocus - layout.first) : direction < 0 ? count : -1;
        int next = std::clamp(index + direction, 0, count - 1);
        if (!fullscreenAvailable && layout.first + next == fullscreenSetting) {
            next = std::clamp(next + direction, 0, count - 1);
        }
        settingsFocus = static_cast<SettingsRow>(layout.first + next);
        revealSettingsRow(next);
    }
}

constexpr std::array<std::string_view, 24> pickerColors{
    "#000000", "#333333", "#666666", "#999999", "#CCCCCC", "#FFFFFF",
    "#FF595E", "#FF924C", "#FFCA3A", "#8AC926", "#1982C4", "#A966E8",
    "#B12442", "#A6541A", "#A78700", "#477A25", "#185A8B", "#643590",
    "#FFB9C1", "#FFD3B3", "#FFF1A3", "#CBE8A2", "#AEDCF6", "#E0C1FD"
};

SDL_Rect App::pickerCell(int index) const
{
    const auto popup = settingsRect();
    return {popup.x + 36 + (index % 6) * touchTarget,
            popup.y + 58 + (index / 6) * touchTarget, touchTarget, touchTarget};
}

void App::chooseSwatch(int index)
{
    colorDraft = pickerColors[index];
    finishColor(true);
}


void App::clickSettings()
{
    if (colorPicker) {
        for (int i = 0; i < 24; ++i) {
            if (hit(pickerCell(i))) { chooseSwatch(i); return; }
        }
        finishColor(false);
        return;
    }
    const auto popup = settingsRect();
    if (!hit(popup) || hit(popupCloseRect(popup))) {
        dismissSettings();
        return;
    }
    const bool canGoBack = settingsDropdown || (settingsPage != SettingsPage::root && settingsPage != SettingsPage::onigiri);
    if (canGoBack && hit(settingsBackRect())) {
        if (settingsDropdown) closeSettingsDropdown();
        else {
            finishEditorWidth(true);
            finishColor(true);
            showSettingsPage(SettingsPage::root);
        }
        return;
    }
    if (settingsDropdown) {
        const auto menu = dropdownMenu();
        if (hit(menu)) {
            const int index = (mouseY - menu.y + dropdownScroll) / touchTarget;
            if (index < dropdownCount(*settingsDropdown)) chooseDropdownOption(index);
        }
        return;
    }
    if (mouseY < popup.y + settingsRowTop || mouseY >= popup.y + popup.h - 4) return;

    const auto& layout = settingsLayout();
    const auto index = layout.first + static_cast<std::size_t>((mouseY - popup.y - settingsRowTop + settingsScroll) / touchTarget);
    if (index >= layout.end || !hit(settingsRow(index))) {
        finishEditorWidth(true);
        finishColor(true);
        return;
    }

    const auto row = static_cast<SettingsRow>(index);
    if (!fullscreenAvailable && row == fullscreenSetting) return;
    settingsFocus.reset();
    if (row == fontSetting && hit(fontFolderButton())) {
        finishEditorWidth(true);
        finishColor(true);
        showCustomFontsFolder();
        return;
    }
    if (row == editorWidthSetting && hit(editorWidthToggle())) {
        finishColor(true);
        const int width = editorWidthInput ? parseEditorWidth(editorWidthInput->text).value_or(editorWidth) : editorWidth;
        editorWidthInput.reset();
        setEditorWidth(width, !fullEditorWidth);
        return;
    }
    if (row == editorWidthSetting && editorWidthInput) {
        if (hit(editorWidthField())) placeFieldCaret(canvas, editorWidthField(), *editorWidthInput, mouseX, true, false);
        return;
    }
    if (row >= colorSettings && row < resetColorsSetting && hit(swatch(row - colorSettings))) {
        enableGamepads();
        selectColor(colorRoles[row - colorSettings]);
        colorPicker = true;
        colorChoice = 0;
        return;
    }
    activateSettingsRow(row);
}

bool App::isFullscreen() const
{
    return fullscreenAvailable && window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void App::toggleFullscreen()
{
    if (!fullscreenAvailable) return;
    if (SDL_SetWindowFullscreen(window, isFullscreen() ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP) != 0) {
        setStatus("Could not switch fullscreen mode.");
    } else {
        resize();
    }
}

void App::toggleMinimalTopBar()
{
    minimalTopBar = !minimalTopBar;
    saveSettings();
}

void App::toggleFocusMode()
{
    dismissSettings();
    focusMode = !focusMode;
    searchFocused = false;
    revealCursor = true;
}
int App::saveTimeout(Clock::time_point now) const
{
    int timeout = -1;
    for (const auto& entry : tabs) {
        if (const auto due = entry.deadline(autosaveIntervals[autosaveChoice])) {
            const auto delay = std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(*due - now));
            const int wait = static_cast<int>(delay.count());
            timeout = timeout < 0 ? wait : std::min(timeout, wait);
        }
    }
    const auto timestamp = historyTime();
    for (const auto& entry : history) {
        if (entry.visible || entry.removeAfter <= 0) continue;
        const auto delay = std::clamp<std::int64_t>(entry.removeAfter - timestamp, 0, 3600000);
        const auto wait = static_cast<int>(delay);
        timeout = timeout < 0 ? wait : std::min(timeout, wait);
    }
    return timeout;
}

std::chrono::seconds App::temporaryCleanupDelay() const
{
    const auto interval = autosaveIntervals[autosaveChoice];
    return 10s + (interval > 0s ? interval : 3s);
}

void App::checkSaveDeadlines(Clock::time_point now)
{
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        auto& entry = tabs[i];
        const auto due = entry.deadline(autosaveIntervals[autosaveChoice]);
        if (!due || *due > now) continue;
        if (entry.autosave && !entry.saveFailed) save(i);
        else writeTemporaryDraft(i);
    }
    expireTemporaryDrafts(historyTime());
}
void App::openSearch()
{
    if (focusMode) toggleFocusMode();
    if (panel != Panel::search) {
        panelBeforeSearch = panel;
        scrollBeforeSearch = panelScroll;
        sidebarBeforeSearch = sidebar;
        panel = Panel::search;
        panelScroll = 0;
    }
    sidebar = true;
    searchFocused = true;
    queryCaret = query.size();
    querySelected = !query.empty();
    updateMatches(!query.empty());
}

void App::closeSearch()
{
    if (panel != Panel::search) return;
    panel = panelBeforeSearch;
    panelScroll = scrollBeforeSearch;
    sidebar = sidebarBeforeSearch;
    searchFocused = false;
    querySelected = false;
}

void App::updateMatches(bool reveal)
{
    matches.clear();
    activeMatch.reset();
    if (query.empty()) {
        panelScroll = 0;
        return;
    }
    // Search treats upper and lower case as the same letter.
    const auto haystack = foldCase(document().text);
    const auto needle = foldCase(query);
    for (auto offset = haystack.find(needle); offset != std::string::npos;
         offset = haystack.find(needle, offset + needle.size())) {
        matches.push_back(offset);
    }
    const auto at = std::lower_bound(matches.begin(), matches.end(), document().selectionStart());
    if (reveal && !matches.empty()) {
        selectMatch(at == matches.end() ? 0 : static_cast<std::size_t>(at - matches.begin()));
    } else {
        const int content = static_cast<int>(matches.size()) * searchRowHeight;
        panelScroll = std::clamp(panelScroll, 0, std::max(0, content - (height - searchListTop)));
        if (at != matches.end() && *at == document().selectionStart() &&
            document().selectionEnd() == *at + query.size()) {
            activeMatch = static_cast<std::size_t>(at - matches.begin());
        }
    }
}

void App::addToQuery(std::string_view input)
{
    if (querySelected) {
        query.clear();
        queryCaret = 0;
    }
    querySelected = false;
    auto text = normalizeText(input);
    std::replace(text.begin(), text.end(), '\n', ' ');
    query.insert(queryCaret, text);
    queryCaret += text.size();
    updateMatches(true);
}

// Moves the search caret to the next or previous character.
std::size_t App::queryStep(std::size_t offset, bool backwards) const
{
    if (backwards) {
        if (!offset) return 0;
        auto start = offset - 1;
        while (start && utf8Continuation(query[start])) --start;
        return start;
    }
    auto next = offset + 1;
    while (next < query.size() && utf8Continuation(query[next])) ++next;
    return std::min(next, query.size());
}

// Places the search caret at the character under the pointer or finger.
void App::setQueryCaretFromPointer()
{
    querySelected = false;
    if (query.empty()) {
        queryCaret = 0;
        return;
    }
    const auto input = searchInputRect();
    const auto layout = queryLayout(canvas, query);
    const auto x = queryTextX(layout, input, queryCaret, false);
    queryCaret = layout.position(static_cast<float>(mouseX) - x);
}

void App::selectMatch(std::size_t index)
{
    const auto offset = matches[index];
    activeMatch = index;
    document().move(offset + query.size());
    document().move(offset, true);
    tab().caretAtWrapEnd = false;
    tab().caretAtWrapEnd = false;
    tab().desiredColumn.reset();
    revealCursor = true;

    const int top = static_cast<int>(index) * searchRowHeight;
    const int visible = std::max(searchRowHeight, height - searchListTop);
    panelScroll = std::clamp(panelScroll, std::max(0, top + searchRowHeight - visible), top);
}

void App::findNext(bool backwards)
{
    if (matches.empty()) return;
    const auto next = activeMatch
        ? (*activeMatch + (backwards ? matches.size() - 1 : 1)) % matches.size()
        : backwards ? matches.size() - 1 : 0;
    selectMatch(next);
}
std::size_t indentationEnd(std::string_view line)
{
    const auto end = line.find_first_not_of(" \t");
    return end == std::string_view::npos ? line.size() : end;
}

std::size_t lineBody(const Document& doc, std::size_t row)
{
    const auto line = doc.line(row);
    const auto indent = indentationEnd(line);
    if (doc.codeLines[row]) return indent;
    if (const auto& item = doc.listItems[row]) return item->body;
    const auto content = line.substr(indent);
    if (const int level = headingLevel(content)) return indent + level + 1;
    if (content.substr(0, 2) == "> ") return indent + 2;
    return indent;
}

void applyLinePrefix(Document& doc, std::string_view prefix, std::size_t first, std::size_t last)
{
    std::string replacement;
    std::size_t cursor = 0;
    for (auto row = first; row <= last; ++row) {
        if (row != first) replacement += '\n';
        const auto line = doc.line(row);
        const auto indent = indentationEnd(line);
        const auto column = row == last ? std::min(doc.selectionEnd() - doc.lines[row], line.size()) : 0;
        if (first != last && indent == line.size()) {
            cursor = replacement.size() + column;
            replacement += line;
            continue;
        }

        // Quoting a list or heading nests that syntax inside the quote.
        const auto body = prefix == "> " && line.substr(indent, 2) != "> " ? indent : lineBody(doc, row);
        cursor = replacement.size() + indent + prefix.size() + (column > body ? column - body : 0);
        replacement += line.substr(0, indent);
        replacement += prefix;
        replacement += line.substr(body);
    }
    doc.replaceAt(doc.lines[first], doc.lines[last] + doc.line(last).size(), replacement, cursor);
}

void App::apply(const Format& format, bool useLineAtEnd)
{
    auto& doc = document();
    const auto start = doc.selectionStart();
    const auto end = doc.selectionEnd();
    const auto first = doc.rowAt(start);
    const auto last = doc.rowAt(start == end ? end : end - 1);
    const std::string_view opening(format.opening);
    const std::string_view closing(format.closing);

    if (format.scope == FormatScope::linePrefix) {
        applyLinePrefix(doc, opening, first, last);
    } else if (format.scope == FormatScope::divider) {
        const auto boundary = doc.lines[last] + doc.line(last).size();
        doc.replaceAt(boundary, boundary, opening, opening.size());
    } else {
        auto begin = start;
        auto finish = end;
        std::string_view suffix;
        const auto line = doc.line(first);
        const bool atEnd = useLineAtEnd && start == end && end == doc.lines[first] + line.size();
        if (atEnd) {
            const auto body = format.scope == FormatScope::fencedBlock ? 0 : lineBody(doc, first);
            const auto textEnd = format.scope == FormatScope::fencedBlock ? line.size() : trimRight(line).size();
            if (textEnd > body) {
                begin = doc.lines[first] + body;
                finish = doc.lines[first] + textEnd;
                suffix = line.substr(textEnd);
            }
        }

        std::string replacement(opening);
        replacement += std::string_view(doc.text).substr(begin, finish - begin);
        replacement += closing;
        replacement += suffix;
        const auto cursor = begin == finish ? opening.size() : replacement.size();
        doc.replaceAt(begin, finish + suffix.size(), replacement, cursor);
    }
    markChanged();
}

SpellingDictionary& App::spelling()
{
    if (!spellingDictionary) spellingDictionary.emplace(writingFolder, bundledDictionaryFolder());
    return *spellingDictionary;
}

TextRanges App::spellingWords(std::size_t row, const TextRanges& excluded) const
{
    const auto& doc = document();
    if (doc.codeLines[row]) return {};
    const auto line = doc.line(row);
    const auto start = doc.lines[row];
    const auto& comments = doc.commentRanges[row];
    auto offset = blockPrefixEnd(line, headingLevel(line), doc.listItems[row]);
    TextRanges words;
    while ((offset = line.find_first_not_of(" \t", offset)) != std::string_view::npos) {
        const auto chunkEnd = std::min(line.find_first_of(" \t", offset), line.size());
        const auto chunk = line.substr(offset, chunkEnd - offset);
        const auto email = chunk.find('.') == std::string_view::npos ? std::string_view::npos : chunk.find('@');
        const auto address = std::min({chunk.find("://"), chunk.find("www."), email});
        auto proseEnd = chunkEnd;
        if (address != std::string_view::npos) {
            const auto separator = chunk.find_last_of("([<", address);
            proseEnd = separator == std::string_view::npos ? offset : offset + separator + 1;
        }
        while (offset < proseEnd) {
            const auto [first, last] = doc.writingWordAt(start + offset);
            const auto begin = first - start;
            const auto end = last - start;
            if (end <= offset) {
                offset = doc.next(start + offset) - start;
                continue;
            }
            offset = end;
            const auto word = line.substr(begin, end - begin);
            const auto overlaps = [&](const auto& range) { return begin < range.second && end > range.first; };
            if (word.size() <= 100 && word.find_first_of("0123456789") == std::string_view::npos &&
                std::none_of(excluded.begin(), excluded.end(), overlaps) &&
                std::none_of(comments.begin(), comments.end(), overlaps)) {
                words.emplace_back(begin, end);
            }
        }
        offset = chunkEnd;
    }
    return words;
}

void App::updateWriting()
{
    if (!writingDictionary && writingView == WritingView::synonyms) {
        writingDictionary.emplace(writingFolder.empty() ? bundledDictionaryFolder() : writingFolder);
    }
    if (writingView == WritingView::translation && !translationDictionary) {
        translationDictionary.emplace(writingFolder, bundledDictionaryFolder());
    }

    const auto& doc = document();
    const std::string_view contents(doc.text);
    auto [begin, end] = doc.writingWordAt(doc.cursor);
    if (doc.hasSelection()) {
        const auto selection = doc.selected();
        const auto first = selection.find_first_not_of(" \t");
        if (first == std::string_view::npos || selection.find_first_of("\r\n") != std::string_view::npos) {
            begin = end = doc.cursor;
        } else {
            begin = doc.selectionStart() + first;
            end = doc.selectionStart() + selection.find_last_not_of(" \t") + 1;
        }
    }
    if (end - begin > 100) begin = end;
    const auto word = contents.substr(begin, end - begin);
    const bool canComplete = !doc.hasSelection() && end == doc.cursor && word.size() >= 2 &&
                             !doc.codeLines[doc.rowAt(begin)];
    if (writing.begin == begin && writing.end == end && writing.word == word &&
        writing.canComplete == canComplete) return;

    panelScroll = 0;
    writing = {};
    writing.begin = begin;
    writing.end = end;
    writing.canComplete = canComplete;
    writing.word = word;
    if (word.empty()) return;

    if (canComplete) lookupWritingCompletion(word);
    if (writingView == WritingView::spelling) {
        const auto row = doc.rowAt(begin);
        const auto line = layout(row);
        const auto words = spellingWords(row, line.spellingExcluded);
        const auto start = doc.lines[row];
        if (std::find(words.begin(), words.end(), std::pair{begin - start, end - start}) == words.end()) return;
        auto& dictionary = spelling();
        if (!dictionary.available(writingLanguage)) return;
        writing.spellingCorrect = dictionary.correct(word, writingLanguage);
        if (!*writing.spellingCorrect) writing.alternatives = dictionary.suggestions(word, writingLanguage);
        return;
    }
    lookupWritingAlternatives(word);
}

void App::lookupWritingCompletion(std::string_view word)
{
    if (!writingDictionary) writingDictionary.emplace(writingFolder.empty() ? bundledDictionaryFolder() : writingFolder);
    if (!writingDictionary->available(writingLanguage)) return;

    const auto& doc = document();
    const std::string_view contents(doc.text);
    const auto begin = writing.begin;
    const auto prefix = WritingDictionary::fold(word);
    auto offset = begin;
    for (int count = 0; count < 64 && offset > 0 && begin - offset < 4096; ++count) {
        offset = doc.previousWord(offset);
        const auto [start, stop] = doc.writingWordAt(offset);
        if (stop > begin || stop - start <= word.size() || stop - start > 100) continue;
        const auto candidate = contents.substr(start, stop - start);
        if (WritingDictionary::fold(candidate).compare(0, prefix.size(), prefix) == 0 &&
            (writingLanguage == WritingLanguage::all || writingDictionary->contains(candidate, writingLanguage))) {
            writing.completion = WritingDictionary::matchCase(std::string(candidate), word);
            break;
        }
    }
    if (writing.completion.empty()) writing.completion = writingDictionary->complete(word, writingLanguage);
}

void App::lookupWritingAlternatives(std::string_view word)
{
    if (writingView == WritingView::synonyms) {
        writing.alternatives = writingDictionary->synonyms(word, writingLanguage);
        return;
    }
    const auto& toEnglish = translationDictionary->lookup(word, WritingLanguage::german);
    const auto& toGerman = translationDictionary->lookup(word, WritingLanguage::english);
    const std::size_t limit = writingLanguage == WritingLanguage::all && !toEnglish.empty() && !toGerman.empty()
        ? 16 : 32;
    if (writingLanguage != WritingLanguage::english) {
        writing.englishTranslations = std::min(limit, toEnglish.size());
        writing.alternatives.insert(writing.alternatives.end(), toEnglish.begin(),
                                    toEnglish.begin() + writing.englishTranslations);
    }
    if (writingLanguage != WritingLanguage::german) {
        writing.alternatives.insert(writing.alternatives.end(), toGerman.begin(),
                                    toGerman.begin() + std::min(limit, toGerman.size()));
    }
}

void App::applyWriting(std::string_view replacement)
{
    if (replacement.empty()) return;
    document().replaceAt(writing.begin, writing.end, replacement, replacement.size());
    markChanged();
}

bool App::writingShortcut(bool cycleAlternatives)
{
    if (!writingVisible()) return false;
    updateWriting();
    if (cycleAlternatives) {
        if (writing.alternatives.empty()) return false;
        const auto index = writing.highlighted ? (*writing.highlighted + 1) % writing.alternatives.size() : 0;
        writing.highlighted = index;
        const int row = static_cast<int>(index) * writingRowHeight;
        const int viewHeight = std::max(writingRowHeight, writingFooterTop() - writingListTop);
        panelScroll = std::clamp(panelScroll, std::max(0, row + writingRowHeight - viewHeight), row);
        return true;
    }
    if (writing.completion.empty()) return false;
    applyWriting(writing.completion);
    return true;
}

SDL_Rect App::writingLanguageButton(std::size_t index) const
{
    constexpr std::array boundaries{0, 18, 59, 100};
    const int available = panelWidth() - 16 - writingFolderSize;
    const int left = available * boundaries[index] / 100;
    const int right = available * boundaries[index + 1] / 100;
    return {8 + left, writingFooterTop() + 5, right - left - 2, writingFolderSize};
}

SDL_Rect App::writingFolderButton() const
{
    return {panelWidth() - 8 - writingFolderSize, writingFooterTop() + 5, writingFolderSize, writingFolderSize};
}

SDL_Rect App::writingViewButton(std::size_t index) const
{
    const int available = panelWidth() - 24;
    const int count = static_cast<int>(writingViewIcons.size());
    const int left = available * static_cast<int>(index) / count;
    const int right = available * static_cast<int>(index + 1) / count;
    return {12 + left, writingViewTop, right - left - 2, touchTarget};
}

SDL_Rect App::writingWordRow() const
{
    return {5, topHeight + 32, panelWidth() - 11, 42};
}

void App::chooseWritingFolder()
{
    const auto start = writingFolder.empty() ? bundledDictionaryFolder() : writingFolder;
    std::optional<fs::path> selected;
#ifdef _WIN32
    if (systemFileDialogs) selected = nativeFileDialog(true, {}, start);
#endif
    if (!selected) selected = browsePath(true, {}, start);
    if (!selected->empty()) setWritingFolder(*selected);
}

void App::setWritingFolder(const fs::path& folder)
{
    const auto selected = canonicalPath(folder);
    if (selected.u8string().find_first_of("\r\n") != std::string::npos) {
        setStatus("The dictionary folder path cannot contain line breaks.");
        return;
    }
    WritingDictionary loaded(selected);
    if (!loaded.available(WritingLanguage::all) && !SpellingDictionary::hasDictionary(selected)) {
        setStatus("Choose a folder with OniMD dictionaries or Hunspell files for German or English.");
        return;
    }
    writingFolder = samePath(selected, canonicalPath(bundledDictionaryFolder())) ? fs::path{} : selected;
    writingDictionary = std::move(loaded);
    translationDictionary.reset();
    spellingDictionary.reset();
    writing = {};
    panelScroll = 0;
    saveSettings();
}

void App::clickWriting()
{
    for (std::size_t index = 0; index < writingViewLabels.size(); ++index) {
        if (!hit(writingViewButton(index))) continue;
        const auto view = static_cast<WritingView>(index);
        if (writingView != view) {
            writingView = view;
            writing = {};
            panelScroll = 0;
            saveSettings();
        }
        return;
    }
    if (mouseY >= writingFooterTop()) {
        for (std::size_t index = 0; index < writingLanguageLabels.size(); ++index) {
            if (!hit(writingLanguageButton(index))) continue;
            const auto language = writingLanguages[index];
            if (writingLanguage != language) {
                writingLanguage = language;
                writing = {};
                panelScroll = 0;
                saveSettings();
            }
            return;
        }
        if (hit(writingFolderButton())) chooseWritingFolder();
        return;
    }
    updateWriting();
    if (hit(writingWordRow()) && !writing.completion.empty()) {
        applyWriting(writing.completion);
    } else if (mouseY >= writingListTop) {
        const auto index = static_cast<std::size_t>((mouseY - writingListTop + panelScroll) / writingRowHeight);
        if (index < writing.alternatives.size()) applyWriting(writing.alternatives[index]);
    }
}

void App::shortcut(SDL_Keysym key)
{
    if (!fullscreenAvailable && key.sym == SDLK_F11) return;
    if (key.sym != SDLK_LSHIFT && key.sym != SDLK_RSHIFT && key.sym != SDLK_TAB) writing.highlighted.reset();
    if (key.sym == SDLK_F9) {
        toggleMinimalTopBar();
        return;
    }
    if (key.sym == SDLK_F11) {
        toggleFullscreen();
        return;
    }
    if (inlineRename) {
        if (key.sym == SDLK_ESCAPE) inlineRename.reset();
        else if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER || key.sym == SDLK_TAB) commitRename();
        else if (editField(inlineRename->field, key)) inlineRename->edited = Clock::now();
        return;
    }
    if (touchMenu) {
        touchMenu.reset();
        if (key.sym == SDLK_ESCAPE) return;
    }
    if (key.sym == SDLK_F10) {
        removedDrafts.clear();
        toggleFocusMode();
        return;
    }
    if (settings) {
        settingsKey(key);
        return;
    }
    const bool command = (key.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
    const bool extend = (key.mod & KMOD_SHIFT) != 0;
    if (key.sym != SDLK_UP && key.sym != SDLK_DOWN && key.sym != SDLK_PAGEUP && key.sym != SDLK_PAGEDOWN &&
        key.sym != SDLK_LSHIFT && key.sym != SDLK_RSHIFT) {
        tab().desiredColumn.reset();
    }
    if (key.sym == SDLK_ESCAPE) {
        if (!removedDrafts.empty()) removedDrafts.clear();
        else if (focusMode) toggleFocusMode();
        else if (panel == Panel::search) closeSearch();
        else {
            SDL_Event quit{};
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
        }
        return;
    }
    if (key.sym == SDLK_F3 && panel == Panel::search) {
        findNext(extend);
        return;
    }
    if (key.sym == SDLK_F2) {
        if (panel == Panel::files && selectedHistory) refreshFiles();
        if (panel == Panel::files && selectedHistory && inHistory(*selectedHistory)) {
            startRename({*selectedHistory, openIndex(*selectedHistory)});
        } else {
            startRename({{}, activeTab});
        }
        return;
    }
    if (command) {
        if (key.sym == SDLK_F4 && !extend) { closeTab(activeTab); return; }
        // Layouts such as QWERTZ report the key that types "+" (the dead acute
        // key, Shift+"+") as a layout-specific keysym instead of SDLK_EQUALS, so
        // the physical scancode and the typed characters are accepted as well.
        // Shift is deliberately ignored: it is how "+" and "_" are reached.
        const bool plusKey = key.sym == SDLK_EQUALS || key.sym == SDLK_KP_PLUS ||
            key.sym == SDLK_PLUS ||
            key.scancode == SDL_SCANCODE_EQUALS || key.scancode == SDL_SCANCODE_KP_PLUS;
        const bool minusKey = key.sym == SDLK_MINUS || key.sym == SDLK_KP_MINUS ||
            key.sym == SDLK_UNDERSCORE ||
            key.scancode == SDL_SCANCODE_MINUS || key.scancode == SDL_SCANCODE_KP_MINUS;
        if (plusKey) { changeTextZoom(1); return; }
        if (minusKey) { changeTextZoom(-1); return; }
        switch (key.sym) {
        case SDLK_q:
            // Ctrl+Q shows the sidebar again; Command+Q stays free for the system quit.
            if (key.mod & KMOD_CTRL) action(Action::sidebar);
            return;
        case SDLK_f: openSearch(); return;
        case SDLK_n: newDocument(); return;
        case SDLK_o: openDialog(); return;
        case SDLK_s:
            if (extend) saveAs();
            else saveManually();
            return;
        case SDLK_w:
            if (extend) closeAll(false);
            else if (key.mod & KMOD_CTRL) action(Action::files);
            else closeTab(activeTab);
            return;
        case SDLK_e: if ((key.mod & KMOD_CTRL) && !extend) action(Action::outline); return;
        case SDLK_r: if ((key.mod & KMOD_CTRL) && !extend) action(Action::format); return;
        case SDLK_t: if ((key.mod & KMOD_CTRL) && !extend) action(Action::writing); return;
        case SDLK_TAB:
            activate(extend ? (activeTab + tabs.size() - 1) % tabs.size() : (activeTab + 1) % tabs.size());
            return;
        case SDLK_a:
            if (searchFocused) querySelected = !query.empty();
            else { document().move(0); document().move(document().text.size(), true); }
            return;
        case SDLK_c:
        case SDLK_x:
            if (searchFocused) {
                if (querySelected) {
                    SDL_SetClipboardText(query.c_str());
                    if (key.sym == SDLK_x) { query.clear(); queryCaret = 0; querySelected = false; updateMatches(false); }
                }
                return;
            }
            if (document().hasSelection()) {
                SDL_SetClipboardText(std::string(document().selected()).c_str());
                if (key.sym == SDLK_x) {
                    document().replace("");
                    markChanged();
                }
            }
            return;
        case SDLK_z:
        case SDLK_y:
            if (!searchFocused) action(extend || key.sym == SDLK_y ? Action::redo : Action::undo);
            return;
        case SDLK_v:
            {
                std::unique_ptr<char, decltype(&SDL_free)> text(SDL_GetClipboardText(), SDL_free);
                if (text && *text) {
                    if (searchFocused) addToQuery(text.get());
                    else insertText(text.get());
                }
            }
            return;
        case SDLK_b: if (!searchFocused) apply(formats[0], false); return;
        case SDLK_i: if (!searchFocused) apply(formats[1], false); return;
        }
    }
    if (searchFocused) {
        if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER || key.sym == SDLK_DOWN) findNext(extend);
        if (key.sym == SDLK_UP) findNext(true);
        if (key.sym == SDLK_LEFT || key.sym == SDLK_RIGHT) {
            const bool backwards = key.sym == SDLK_LEFT;
            const auto caret = querySelected ? (backwards ? 0 : query.size()) : queryCaret;
            queryCaret = queryStep(caret, backwards);
            querySelected = false;
        }
        if (key.sym == SDLK_HOME) {
            queryCaret = 0;
            querySelected = false;
        }
        if (key.sym == SDLK_END) {
            queryCaret = query.size();
            querySelected = false;
        }
        if (key.sym == SDLK_BACKSPACE || key.sym == SDLK_DELETE) {
            const auto from = querySelected ? 0 : queryCaret;
            const auto to = querySelected ? query.size() :
                queryStep(queryCaret, key.sym == SDLK_BACKSPACE);
            if (from != to) {
                query.erase(from, to - from);
                queryCaret = from;
                querySelected = false;
                updateMatches(true);
            }
        }
        return;
    }
    const auto row = document().rowAt(document().cursor);
    switch (key.sym) {
    case SDLK_LEFT:
        tab().caretAtWrapEnd = false;
        if (!extend && !command && document().hasSelection()) document().move(document().selectionStart());
        else document().move(command ? document().previousWord(document().cursor) : document().previous(document().cursor), extend);
        break;
    case SDLK_RIGHT:
        tab().caretAtWrapEnd = false;
        if (!extend && !command && document().hasSelection()) document().move(document().selectionEnd());
        else document().move(command ? document().nextWord(document().cursor) : document().next(document().cursor), extend);
        break;
    case SDLK_UP:
    case SDLK_DOWN:
    case SDLK_PAGEUP:
    case SDLK_PAGEDOWN: {
        const auto line = layout(row);
        const auto offset = document().cursor - document().lines[row];
        const auto visualRow = line.caretRow(offset, tab().caretAtWrapEnd);
        if (!tab().desiredColumn) tab().desiredColumn = line.rows[visualRow].pixel(offset);
        const bool page = key.sym == SDLK_PAGEUP || key.sym == SDLK_PAGEDOWN;
        const bool up = key.sym == SDLK_UP || key.sym == SDLK_PAGEUP;
        const auto area = editorArea();
        const int cursorY = lineTop(row) + line.top(visualRow);
        const int delta = page ? (up ? -area.h : area.h) : up ? -1 : line.height(visualRow);
        const int targetY = std::clamp(cursorY + delta, 0, lineTop(document().lines.size()) - 1);
        const int screenY = area.y + targetY - tab().scrollY;
        const auto target = hitRow(screenY);
        const auto targetLine = layout(target);
        moveToVisualRow(target, targetLine, hitVisualRow(target, targetLine, screenY), *tab().desiredColumn, extend);
        if (page) {
            const int limit = std::max(0, lineTop(document().lines.size()) - area.h);
            tab().scrollY = std::clamp(tab().scrollY + delta, 0, limit);
        }
        break;
    }
    case SDLK_HOME:
    case SDLK_END: {
        const bool home = key.sym == SDLK_HOME;
        if (command) {
            document().move(home ? 0 : document().text.size(), extend);
            tab().caretAtWrapEnd = false;
        } else {
            const auto line = layout(row);
            const auto visualRow = line.caretRow(document().cursor - document().lines[row], tab().caretAtWrapEnd);
            const auto& visual = line.rows[visualRow];
            document().move(document().lines[row] + (home ? visual.begin : visual.end), extend);
            tab().caretAtWrapEnd = !home && visualRow + 1 < line.rows.size();
        }
        break;
    }
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        if (extend || !continueList(document())) document().replace("\n");
        markChanged();
        break;
    case SDLK_TAB:
        if (indentList(document(), extend)) {
            markChanged();
            break;
        }
        if (!command && !(key.mod & KMOD_ALT) && !document().listItems[document().rowAt(document().selectionStart())] &&
            !document().codeLines[row] && writingShortcut(extend)) return;
        if (extend) return;
        document().replace("    ");
        markChanged();
        break;
    case SDLK_BACKSPACE:
    case SDLK_DELETE: {
        auto begin = document().selectionStart();
        auto end = document().selectionEnd();
        if (begin == end) {
            const auto caret = begin;
            const bool backwards = key.sym == SDLK_BACKSPACE;
            const auto markdownPair = command ? std::nullopt : document().markdownPairDeletion(caret, backwards);
            if (markdownPair) {
                begin = markdownPair->first;
                end = markdownPair->second;
            } else if (backwards) {
                begin = command ? document().previousWord(caret) : document().previous(caret);
                // Removing one half of a pair the editor closed also removes the other half.
                if (!command && autoPair && emptyPair(document(), *autoPair) &&
                    (caret == *autoPair + 1 || caret == *autoPair + 2)) {
                    begin = *autoPair;
                }
            } else {
                end = command ? document().nextWord(caret) : document().next(caret);
                if (!command && autoPair && emptyPair(document(), *autoPair) && caret == *autoPair) {
                    end = caret + 2;
                }
            }
        }
        if (begin != end) {
            const auto group = command || document().hasSelection() ? Document::EditGroup::separate :
                key.sym == SDLK_BACKSPACE ? Document::EditGroup::backspace : Document::EditGroup::deleteForward;
            document().erase(begin, end, group);
            markChanged();
        }
        break;
    }
    default: return;
    }
    revealCursor = true;
}

void App::changeTextZoom(int steps)
{
    const int nextZoom = std::clamp(zoom + steps * zoomStep, minZoom, maxZoom);
    if (zoom == nextZoom) return;
    zoom = nextZoom;
    tab().desiredColumn.reset();
    revealCursor = true;
    saveSettings();
}

void App::action(Action value)
{
    tab().desiredColumn.reset();
    const auto selectPanel = [&](Panel next) {
        if (sidebarVisible() && panel == next) {
            if (next == Panel::search) closeSearch();
            sidebar = false;
            searchFocused = false;
            saveSettings();
        } else if (next == Panel::search) {
            openSearch();
        } else {
            showPanel(next);
        }
    };
    switch (value) {
    case Action::sidebar:
        sidebar = !sidebar;
        if (!sidebar) searchFocused = false;
        if (panel != Panel::search) saveSettings();
        break;
    case Action::files: selectPanel(Panel::files); break;
    case Action::outline: selectPanel(Panel::outline); break;
    case Action::format: selectPanel(Panel::format); break;
    case Action::writing: selectPanel(Panel::writing); break;
    case Action::smaller:
    case Action::larger:
        changeTextZoom(value == Action::larger ? 1 : -1);
        break;
    case Action::mode:
        mode = mode == Mode::edit ? Mode::live : Mode::edit;
        saveSettings();
        break;
    case Action::search: selectPanel(Panel::search); break;
    case Action::undo:
        if (!clearedHistory.empty() && (undoHistoryFirst || document().undoHistory.empty())) {
            undoHistoryRemoval();
        } else if (!document().undoHistory.empty()) {
            document().undo();
            markChanged();
        }
        break;
    case Action::redo:
        if (!document().redoHistory.empty()) { document().redo(); markChanged(); }
        break;
    case Action::onigiri:
    case Action::settings: {
        const bool onigiri = value == Action::onigiri;
        const bool sameMenu = settings && onigiri == (settingsPage == SettingsPage::onigiri);
        if (settings) dismissSettings();
        if (!sameMenu) {
            showSettingsPage(onigiri ? SettingsPage::onigiri : SettingsPage::root);
            enableGamepads();
            updateTheme(true);
        }
        break;
    }
    }
    revealCursor = true;
}

void App::click(int clicks, std::optional<Clock::time_point> touchTime)
{
    const bool fromTouch = touchTime.has_value();
    const auto previousFileTap = std::exchange(pendingFileTap, std::nullopt);
    writing.highlighted.reset();
    if (clickRemovedDraftReport()) return;
    if (inlineRename) {
        SDL_Rect field{};
        if (inlineRename->inTitle) field = titleRenameRect();
        else {
            const auto rows = fileRows();
            if (const auto index = renameRowIndex(rows);
                index && mouseY >= fileListTop && mouseY < addDocumentRect(rows.size()).y) {
                field = renameFieldRect(*index, rows[*index]);
            }
        }
        if (hit(field)) {
            placeFieldCaret(canvas, field, inlineRename->field, mouseX, true, clicks > 1);
            inlineRename->edited = Clock::now();
            return;
        }
        commitRename();
        return;
    }
    if (touchMenu) {
        const auto menu = touchMenuRect();
        const auto anchor = *touchMenu;
        touchMenu.reset();
        if (hit(menu)) {
            constexpr std::array<SDL_Keycode, 4> commands{SDLK_x, SDLK_c, SDLK_v, SDLK_a};
            const auto index = std::min(touchMenuLabels.size() - 1,
                                        static_cast<std::size_t>((mouseX - menu.x) / touchMenuButtonWidth));
            SDL_Keysym key{};
            key.sym = commands[index];
            key.mod = KMOD_CTRL;
            shortcut(key);
            if (key.sym == SDLK_a) touchMenu = anchor;
            return;
        }
    }

    for (std::size_t i = 0; i < toolbar.size(); ++i) {
        if (hit(toolbarRect(i))) {
            const auto tool = toolbar[i].action;
            if (settings && tool != Action::settings && tool != Action::onigiri) dismissSettings();
            action(tool);
            return;
        }
    }

    if (settings) {
        clickSettings();
        return;
    }
    if (clicks > 1 && hit(fromTouch ? titleRenameRect() : titleNameRect())) {
        startRename({{}, activeTab}, true);
        return;
    }
    if (!fromTouch && startScrollbarDrag()) {
        SDL_CaptureMouse(SDL_TRUE);
        return;
    }
    if (sidebarVisible() && mouseX < panelWidth() && mouseY >= topHeight) {
        if (panel == Panel::writing) {
            clickWriting();
            return;
        }
        if (panel == Panel::search) {
            if (hit(searchField())) {
                searchFocused = true;
                setQueryCaretFromPointer();
            } else if (mouseY >= searchListTop) {
                const auto index = static_cast<std::size_t>((mouseY - searchListTop + panelScroll) / searchRowHeight);
                if (index < matches.size()) {
                    selectMatch(index);
                    searchFocused = false;
                    querySelected = false;
                }
            }
            return;
        }
        if (panel == Panel::files) {
            if (hit(fileToolbarRect(0))) { newSavedDocument(); return; }
            if (hit(fileToolbarRect(1))) { openDialog(); return; }
            if (hit(fileToolbarRect(2))) { saveManually(); return; }

            if (hit(fileToolbarRect(clearHistoryButton))) {
                confirmClearHistory();
                return;
            }
            const auto rows = fileRows();
            if (hit(addDocumentRect(rows.size()))) { newDocument(); return; }
            if (const auto index = fileRowAtPointer(rows.size())) {
                const auto& item = rows[*index];
                if (mouseX >= panelWidth() - 56) {
                    if (item.tab) closeTab(*item.tab);
                    else removeHistoryEntries({item.file});
                } else if (touchTime && (!item.tab || !tabs[*item.tab].referenceDoc)) {
                    touchTaps.reset();
                    if (previousFileTap && item.refersTo(previousFileTap->row) &&
                        *touchTime <= previousFileTap->deadline) {
                        startRename(item);
                    } else {
                        // Opening a history entry or activating a clipped tab can move the tapped row.
                        pendingFileTap = PendingFileTap{item, *touchTime + doubleTapInterval};
                    }
                } else if (clicks > 1 && item.tab && *item.tab == activeTab) {
                    startRename(item);
                } else if (item.tab) {
                    activate(*item.tab);
                } else {
                    open(item.file);
                }
            }
            return;
        }
        if (panel == Panel::outline && showCounts && mouseY >= height - outlineFooterHeight) return;
        const int itemY = mouseY - topHeight - 10;
        if (itemY < 0) return;
        const auto index = static_cast<std::size_t>((itemY + panelScroll) / (panel == Panel::outline ? outlineRowHeight : rowHeight));
        if (panel == Panel::format && index < formats.size()) {
            apply(formats[index], true);
        } else if (panel == Panel::outline) {
            const auto& items = headings();
            if (index < items.size()) {
                document().move(document().lines[items[index].row]);
                tab().caretAtWrapEnd = false;
                tab().desiredColumn.reset();
                tab().scrollY = lineTop(items[index].row);
                revealCursor = false;
            }
        }
        return;
    }
    if (focusMode || mouseY >= topHeight) {
        selectedHistory.reset();
        searchFocused = false;
        const auto modifiers = SDL_GetModState();
        const bool extend = (modifiers & KMOD_SHIFT) != 0;
        const bool webLinks = tab().referenceDoc || (!fromTouch && (modifiers & (KMOD_CTRL | KMOD_GUI)));
        if ((clicks == 1 || fromTouch) && (clickTask() || (!extend && clickLink(webLinks)))) return;
        placeCaret(extend);
        if (clicks > 1) {
            selectWordOrLine(clicks);
            if (fromTouch && document().hasSelection()) touchMenu = SDL_Point{mouseX, mouseY};
        }
        if (!fromTouch) {
            dragging = true;
            SDL_CaptureMouse(SDL_TRUE);
        }
    }
}

void App::checkFileTap(Clock::time_point now)
{
    if (!pendingFileTap || touch || now <= pendingFileTap->deadline) return;
    const auto pending = std::exchange(pendingFileTap, std::nullopt);
    if (!sidebarVisible() || panel != Panel::files || settings || inlineRename) return;
    if (pending->row.tab) {
        if (*pending->row.tab < tabs.size() && *pending->row.tab != activeTab) activate(*pending->row.tab);
    } else if (showHistory) {
        open(pending->row.file);
    }
}

std::optional<std::size_t> App::taskAtPointer()
{
    if (mode != Mode::live || !hit(editorArea())) return {};
    const auto row = hitRow(mouseY);
    const auto& item = document().listItems[row];
    if (!item || !item->checkbox) return {};

    const auto wrapped = layout(row);
    const auto visual = hitVisualRow(row, wrapped, mouseY);
    const auto& line = wrapped.rows[visual];
    const auto target = static_cast<float>(mouseX - writingColumn().x);
    if (line.checkbox) {
        const auto box = *line.checkbox;
        const float radius = std::max(touchTarget, box.size + 11) / 2.0f;
        if (std::abs(target - box.centerX) > radius) return {};
    } else {
        const auto check = *item->checkbox;
        if (check < line.begin || check >= line.end) return {};
        if (target < line.pixel(check - 1) || target > line.pixel(item->checkboxEnd + 1)) return {};
    }
    return row;
}

std::optional<Link> App::linkAtPointer(bool webLinks)
{
    const auto area = writingColumn();
    if ((!webLinks && mode != Mode::live) || !hit(area)) return {};
    const auto row = hitRow(mouseY);
    const auto wrapped = layout(row);
    const int y = mouseY - area.y + tab().scrollY - lineTop(row);
    if (y >= wrapped.height()) return {};
    const auto& line = wrapped.rows[wrapped.rowAt(y)];
    const auto x = static_cast<float>(mouseX - area.x);
    const auto link = std::find_if(wrapped.links.begin(), wrapped.links.end(), [&](const Link& target) {
        if (target.web ? !webLinks : mode != Mode::live) return false;
        if (target.begin >= line.end || target.end <= line.begin) return false;
        return x >= line.pixel(std::max(target.begin, line.begin)) &&
               x < line.pixel(std::min(target.end, line.end));
    });
    return link == wrapped.links.end() ? std::nullopt : std::optional{*link};
}

bool App::clickLink(bool webLinks)
{
    const auto link = linkAtPointer(webLinks);
    if (!link) return false;
    if (link->web) {
        if (SDL_OpenURL(std::string(link->target).c_str()) != 0) setStatus("Could not open the link.");
        return true;
    }
    auto target = link->target;
    const auto hash = target.find('#');
    const std::string heading(trimRight(hash == std::string_view::npos ? std::string_view{} : target.substr(hash + 1)));
    target = trimRight(target.substr(0, hash));
    const auto first = target.find_first_not_of(" \t");
    if (first != std::string_view::npos) target.remove_prefix(first);
    fs::path file;
    if (!target.empty()) {
        auto relative = fs::u8path(target);
        if (absolutePath(relative) || relative.has_root_name()) {
            setStatus("Note links use local relative paths.");
            return true;
        }
        if (!relative.has_extension()) relative += ".md";
        const auto parent = document().path.empty() ? documentsDirectory() : document().path.parent_path();
        const auto regularFile = [](const fs::path& candidate) {
            std::error_code error;
            return fs::is_regular_file(candidate, error);
        };
        if (regularFile(parent / relative)) file = parent / relative;
        else if (regularFile(documentsDirectory() / relative)) file = documentsDirectory() / relative;
        else if (!relative.has_parent_path()) {
            std::error_code error;
            for (fs::recursive_directory_iterator item(documentsDirectory(), fs::directory_options::skip_permission_denied, error), end;
                 !error && item != end; item.increment(error)) {
                if (samePath(item->path().filename(), relative) && regularFile(item->path())) {
                    if (!file.empty()) {
                        setStatus("More than one note matches this link. Include its folder.");
                        return true;
                    }
                    file = item->path();
                }
            }
        }
        if (file.empty()) {
            setStatus("Linked note was not found.");
            return true;
        }
        open(file);
        if (!samePath(document().path, canonicalPath(file))) return true;
    }
    if (!heading.empty()) {
        for (const auto& entry : headings()) {
            if (SDL_strcasecmp(std::string(entry.title).c_str(), heading.c_str()) == 0) {
                document().move(document().lines[entry.row]);
                revealCursor = true;
                return true;
            }
        }
        setStatus("The linked heading was not found.");
    }
    return true;
}

bool App::clickTask()
{
    if (SDL_GetModState() & KMOD_SHIFT) return false;
    const auto row = taskAtPointer();
    if (!row || !toggleTask(document(), *row)) return false;
    markChanged();
    revealCursor = false;
    return true;
}
void App::placeCaret(bool extend)
{
    tab().desiredColumn.reset();
    const auto row = hitRow(mouseY);
    const auto line = layout(row);
    moveToVisualRow(row, line, hitVisualRow(row, line, mouseY), static_cast<float>(mouseX - writingColumn().x), extend);
    revealCursor = true;
}

void App::selectWordOrLine(int clicks)
{
    const auto row = document().rowAt(document().cursor);
    const auto start = document().lines[row];
    const auto end = start + document().line(row).size();
    if (clicks >= 3 || start == end) {
        document().move(start);
        document().move(row + 1 < document().lines.size() ? document().lines[row + 1] : end, true);
        return;
    }
    const auto [left, right] = document().wordAt(document().cursor);
    document().move(left);
    document().move(right, true);
}

void App::dragSelection()
{
    const auto area = editorArea();
    if (mouseY < area.y || mouseY >= area.y + area.h) {
        const int distance = mouseY < area.y ? mouseY - area.y : mouseY - area.y - area.h + 1;
        const int limit = std::max(0, lineTop(document().lines.size()) - area.h);
        tab().scrollY = std::clamp(tab().scrollY + std::clamp(distance, -25, 25), 0, limit);
    }
    placeCaret(true);
    revealCursor = false;
}

void App::stopDragging()
{
    if (!dragging && !scrollbarGrab) return;
    dragging = false;
    scrollbarGrab.reset();
    SDL_CaptureMouse(SDL_FALSE);
}

void App::resize()
{
    syncViewport(true);
    // Windows can finish resizing the back buffer after the window event.
    resizeCheckUntil = Clock::now() + 180ms;
}

void App::syncViewport(bool force)
{
    if (!window) return;
    SDL_Point windowSize{};
    SDL_Point pixels{};
    SDL_GetWindowSize(window, &windowSize.x, &windowSize.y);
    if (SDL_GetRendererOutputSize(canvas.renderer, &pixels.x, &pixels.y) != 0 ||
        windowSize.x <= 0 || windowSize.y <= 0 || pixels.x <= 0 || pixels.y <= 0) return;
    if (!force && windowSize.x == windowPixels.x && windowSize.y == windowPixels.y &&
        pixels.x == renderSize.x && pixels.y == renderSize.y) return;

    // Keep room for the toolbar and dialogs when a scaled window is resized.
    const float uiScale = largerUi ? std::max(1.f, std::min({1.25f, windowSize.x / 680.f, windowSize.y / 480.f})) : 1.f;
    const int logicalWidth = static_cast<int>(std::lround(windowSize.x / uiScale));
    const int logicalHeight = static_cast<int>(std::lround(windowSize.y / uiScale));
    const auto scaleX = static_cast<float>(pixels.x) / logicalWidth;
    const auto scaleY = static_cast<float>(pixels.y) / logicalHeight;
    if (SDL_RenderSetScale(canvas.renderer, scaleX, scaleY) != 0 ||
        SDL_RenderSetViewport(canvas.renderer, nullptr) != 0) return;
    width = logicalWidth;
    height = logicalHeight;
    windowPixels = windowSize;
    renderSize = pixels;
    tab().desiredColumn.reset();
    auto& scroll = activeSettingsScroll();
    scroll = std::clamp(scroll, 0, settingsScrollLimit());
}
ScrollArea App::scrollArea() const
{
    if (settings) return hit(settingsRect()) ? ScrollArea::settings : ScrollArea::none;
    if (touchMenu && hit(touchMenuRect())) return ScrollArea::none;
    if (sidebarVisible() && mouseX >= 0 && mouseX < panelWidth() && mouseY >= topHeight) {
        if (panel == Panel::writing && mouseY >= writingFooterTop()) return ScrollArea::none;
        return ScrollArea::sidebar;
    }
    if (hit(toolbarRect(onigiriToolbarIndex)) || hit(toolbarRect(toolbar.size() - 1))) return ScrollArea::none;
    const bool overBody = mouseX >= panelWidth() && mouseX < width &&
                          mouseY >= (focusMode ? 0 : topHeight) && mouseY < height;
    return overBody ? ScrollArea::editor : ScrollArea::none;
}

int App::sidebarScrollLimit()
{
    if (panel == Panel::writing) {
        return std::max(0, static_cast<int>(writing.alternatives.size()) * writingRowHeight -
                           std::max(0, writingFooterTop() - writingListTop));
    }
    if (panel == Panel::search) {
        return std::max(0, static_cast<int>(matches.size()) * searchRowHeight - (height - searchListTop));
    }
    const auto count = panel == Panel::format ? formats.size()
                       : panel == Panel::files ? fileRows().size() : headings().size();
    const int available = panel == Panel::files ? height - fileListBottomMargin - fileListTop - newDocumentRowHeight
                        : height - topHeight - 10 - (panel == Panel::outline && showCounts ? outlineFooterHeight : 0);
    return std::max(0, static_cast<int>(count) * (panel == Panel::outline ? outlineRowHeight : rowHeight) - available);
}

int App::editorScrollLimit()
{
    return std::max(0, lineTop(document().lines.size()) - editorArea().h + 8);
}

SDL_Rect App::scrollbarTrack() const
{
    const auto area = editorArea();
    if (!showScrollbar) return {};
    return {width - 32, focusMode ? std::max(topHeight, area.y) : area.y, 32,
            focusMode ? std::max(0, area.y + area.h - topHeight) : area.h};
}

SDL_Rect App::scrollbarThumb(SDL_Rect track, int limit) const
{
    const int thumbHeight = std::clamp(
        static_cast<int>(track.h * (editorArea().h / (editorArea().h + static_cast<double>(limit)))),
        std::min(48, track.h), track.h);
    const int offset = static_cast<int>(std::lround((track.h - thumbHeight) *
        (std::clamp(tab().scrollY, 0, limit) / static_cast<double>(limit))));
    return {track.x, track.y + offset, track.w, thumbHeight};
}

bool App::startScrollbarDrag()
{
    const auto track = scrollbarTrack();
    if (!hit(track)) return false;
    const int limit = editorScrollLimit();
    if (!limit) return false;

    const auto thumb = scrollbarThumb(track, limit);
    // Keep the exact scroll position when the displayed thumb was rounded to a pixel.
    const auto offset = (track.h - thumb.h) * (std::clamp(tab().scrollY, 0, limit) / static_cast<double>(limit));
    scrollbarGrab = hit(thumb) ? mouseY - track.y - offset : thumb.h / 2.0;
    dragScrollbar();
    return true;
}

void App::dragScrollbar()
{
    const auto track = scrollbarTrack();
    const int limit = editorScrollLimit();
    if (!limit || SDL_RectEmpty(&track)) return;
    const int travel = track.h - scrollbarThumb(track, limit).h;
    if (travel > 0) {
        const auto offset = std::clamp(mouseY - track.y - *scrollbarGrab, 0.0, static_cast<double>(travel));
        tab().scrollY = static_cast<int>(std::lround(limit * (offset / travel)));
    }
    revealCursor = false;
}

void App::scrollBy(ScrollArea area, int y)
{
    switch (area) {
    case ScrollArea::sidebar:
        panelScroll = std::clamp(panelScroll + y, 0, sidebarScrollLimit());
        break;
    case ScrollArea::editor:
        if (y != 0) {
            const int limit = editorScrollLimit();
            tab().scrollY = std::clamp(tab().scrollY + y, 0, limit);
        }
        revealCursor = false;
        break;
    case ScrollArea::settings: {
        auto& scroll = activeSettingsScroll();
        scroll = std::clamp(scroll + y, 0, settingsScrollLimit());
        break;
    }
    case ScrollArea::none:
        break;
    }
}

void App::scroll(int delta)
{
    if (!removedDrafts.empty() && hit(removedDraftReportRect())) {
        if (delta) shiftRemovedDraftPage(delta > 0 ? -1 : 1);
        return;
    }
    touchMenu.reset();
    const auto area = scrollArea();
    const int step = area == ScrollArea::sidebar ? (panel == Panel::search ? searchRowHeight : panel == Panel::outline ? outlineRowHeight : rowHeight) : 54;
    scrollBy(area, -delta * step);
}

void App::mouseWheel(const SDL_MouseWheelEvent& event)
{
    if (touch || event.which == SDL_TOUCH_MOUSEID) return;
    pendingFileTap.reset();
    const int direction = event.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
    if (settings || !(SDL_GetModState() & (KMOD_CTRL | KMOD_GUI))) {
        wheelZoomRemainder = 0;
        scroll(direction * event.y);
        return;
    }

    float delta = static_cast<float>(event.y);
#if SDL_VERSION_ATLEAST(2, 0, 18)
    if (event.preciseY != 0) delta = event.preciseY;
#endif
    delta *= direction;
    if (!std::isfinite(delta) || delta == 0) return;
    touchMenu.reset();
    wheelZoomRemainder = std::clamp(wheelZoomRemainder + delta, -maxZoomSteps, maxZoomSteps);
    const int steps = static_cast<int>(wheelZoomRemainder);
    wheelZoomRemainder -= steps;
    if (steps) changeTextZoom(steps);
    if ((zoom == minZoom && delta < 0) || (zoom == maxZoom && delta > 0)) wheelZoomRemainder = 0;
}

SDL_Point App::fingerPoint(const SDL_TouchFingerEvent& event) const
{
    return {
        std::clamp(static_cast<int>(std::lround(event.x * width)), 0, width - 1),
        std::clamp(static_cast<int>(std::lround(event.y * height)), 0, height - 1)
    };
}

void App::fingerEvent(const SDL_TouchFingerEvent& event, Clock::time_point now)
{
    const auto point = fingerPoint(event);
    if (event.type == SDL_FINGERDOWN) {
        if (touch) return;
        stopDragging();
        mouseX = point.x;
        mouseY = point.y;
        const bool overDraftReport = !removedDrafts.empty() && hit(removedDraftReportRect());
        const auto area = overDraftReport ? ScrollArea::none : scrollArea();
        const bool onScrollbar = area == ScrollArea::editor && startScrollbarDrag();
        const bool canSelect = (!settings && !inlineRename && !tab().referenceDoc && hit(titleRenameRect())) ||
            (area == ScrollArea::editor && !onScrollbar && !taskAtPointer()) ||
            (area == ScrollArea::sidebar && panel == Panel::files && !inlineRename &&
             mouseX < panelWidth() - 56 && fileRowAtPointer(fileRows().size()));
        touch = TouchGesture{event.touchId, event.fingerId, point, point, now, area, canSelect};
        if (onScrollbar) {
            pendingFileTap.reset();
            touchTaps.reset();
            touch->phase = TouchPhase::scrollbar;
        }
        return;
    }
    if (!touch || event.touchId != touch->device || event.fingerId != touch->finger) return;
    moveTouch(point);

    if (event.type == SDL_FINGERUP) {
        checkTouchHold(now);
        const auto phase = touch->phase;
        const auto pressedAt = touch->pressedAt;
        touch.reset();
        if (phase == TouchPhase::scrollbar) scrollbarGrab.reset();
        if (phase == TouchPhase::pending) click(touchTaps.count(point, pressedAt), pressedAt);
        else if (phase == TouchPhase::selecting) touchMenu = point;
        mouseX = mouseY = -1;
    }
}

void App::moveTouch(SDL_Point point)
{
    auto& gesture = *touch;
    mouseX = point.x;
    mouseY = point.y;
    if (gesture.phase == TouchPhase::pending) {
        if (touchDistance(point, gesture.start) < touchSlop) return;
        pendingFileTap.reset();
        touchTaps.reset();
        touchMenu.reset();
        gesture.phase = TouchPhase::scrolling;
    }

    const int dx = gesture.last.x - point.x;
    const int dy = gesture.last.y - point.y;
    if (gesture.phase == TouchPhase::selecting) {
        if (dx != 0 || dy != 0) dragSelection();
    } else if (gesture.phase == TouchPhase::scrollbar && scrollbarGrab) {
        dragScrollbar();
    } else if (gesture.phase == TouchPhase::scrolling) {
        scrollBy(gesture.area, dy);
    }
    gesture.last = point;
}

void App::checkTouchHold(Clock::time_point now)
{
    if (!touch || touch->phase != TouchPhase::pending || !touch->canSelect ||
        now - touch->pressedAt < touchHold) return;
    pendingFileTap.reset();
    touchTaps.reset();
    if (touch->area == ScrollArea::none) {
        touch->phase = TouchPhase::handled;
        startRename({{}, activeTab}, true);
        return;
    }
    if (touch->area == ScrollArea::sidebar) {
        touch->phase = TouchPhase::handled;
        const auto rows = fileRows();
        if (const auto index = fileRowAtPointer(rows.size())) startRename(rows[*index]);
        return;
    }
    touch->phase = TouchPhase::selecting;
    touch->last = {mouseX, mouseY};
    searchFocused = false;
    placeCaret(false);
    if (!document().line(document().rowAt(document().cursor)).empty()) selectWordOrLine(2);
}

int App::waitTimeout(Clock::time_point now) const
{
    int timeout = saveTimeout(now);
    if (now < resizeCheckUntil) timeout = timeout < 0 ? 16 : std::min(timeout, 16);
    if (inlineRename && !inlineRename->field.hasSelection()) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - inlineRename->edited);
        const int delay = 500 - static_cast<int>(elapsed.count() % 500);
        timeout = timeout < 0 ? delay : std::min(timeout, delay);
    }
    if (!status.empty()) {
        const int remaining = static_cast<int>(std::max(0ms,
            std::chrono::ceil<std::chrono::milliseconds>(statusDeadline - now)).count());
        timeout = timeout < 0 ? remaining : std::min(timeout, remaining);
    }
    if (touch && touch->phase == TouchPhase::pending && touch->canSelect) {
        const int remaining = static_cast<int>(std::max(0ms,
            std::chrono::ceil<std::chrono::milliseconds>(touch->pressedAt + touchHold - now)).count());
        timeout = timeout < 0 ? remaining : std::min(timeout, remaining);
    }
    if (pendingFileTap && !touch) {
        const int remaining = static_cast<int>(std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(
            pendingFileTap->deadline - now)).count());
        timeout = timeout < 0 ? remaining : std::min(timeout, remaining);
    }
    const bool touchSelecting = touch && touch->phase == TouchPhase::selecting;
    if ((dragging || touchSelecting) && !hit(editorArea())) {
        timeout = timeout < 0 ? 30 : std::min(timeout, 30);
    }
    return timeout;
}
SDL_Rect App::touchMenuRect() const
{
    const auto area = editorArea();
    constexpr int width = static_cast<int>(touchMenuLabels.size() - 1) * touchMenuButtonWidth + selectAllButtonWidth;
    const int x = std::clamp(touchMenu->x - width / 2, area.x, area.x + std::max(0, area.w - width));
    const int above = touchMenu->y - touchTarget - 10;
    const int y = std::clamp(above >= area.y ? above : touchMenu->y + 22,
                             area.y, height - touchTarget - 8);
    return {x, y, width, touchTarget};
}

void App::drawTouchMenu()
{
    const auto rect = touchMenuRect();
    const auto& ink = palette();
    canvas.fill({rect.x - 1, rect.y - 1, rect.w + 2, rect.h + 2}, ink.border);
    canvas.fill(rect, ink.panel);
    for (std::size_t i = 0; i < touchMenuLabels.size(); ++i) {
        const int x = rect.x + static_cast<int>(i) * touchMenuButtonWidth;
        if (i) canvas.fill({x, rect.y + 8, 1, rect.h - 16}, ink.border);
        const auto* label = touchMenuLabels[i];
        const int buttonWidth = i + 1 == touchMenuLabels.size() ? selectAllButtonWidth : touchMenuButtonWidth;
        canvas.text(label, x + (buttonWidth - canvas.width(label, 15)) / 2,
                    rect.y + 11, 15, ink.text);
    }
}
void App::drawToolbar()
{
    const auto& ink = palette();
    if (!focusMode) {
        canvas.fill({0, 0, width, topHeight}, ink.top);
        if (!minimalTopBar && toolbarTarget() == touchTarget) {
            canvas.fill({toolbarRect(toolbarRightStart + 1).x - 5, 13, 1, 30}, ink.border);
        }
        canvas.fill({0, topHeight - 1, width, 1}, ink.border);
    }
    for (std::size_t i = 0; i < toolbar.size(); ++i) {
        const auto button = toolbarRect(i);
        if (SDL_RectEmpty(&button)) continue;
        const auto tool = toolbar[i].action;
        const bool active = (tool == Action::format && sidebar && panel == Panel::format) ||
                            (tool == Action::files && sidebar && panel == Panel::files) ||
                            (tool == Action::outline && sidebar && panel == Panel::outline) ||
                            (tool == Action::writing && writingVisible()) ||
                            (tool == Action::search && sidebar && panel == Panel::search) ||
                            (tool == Action::settings && settings && settingsPage != SettingsPage::onigiri) ||
                            (tool == Action::onigiri && settings && settingsPage == SettingsPage::onigiri);
        if (active || hit(button)) {
            canvas.fill({button.x + 2, button.y + 3, button.w - 4, button.h - 6}, active ? ink.active : ink.hover);
        }
        const auto glyph = tool == Action::mode && mode == Mode::live ? PhosphorIcons::Icon::eye : toolbar[i].icon;
        const bool accented = i >= toolbarRightStart || tool == Action::search || (tool == Action::sidebar && sidebar);
        const bool disabled = (tool == Action::undo && document().undoHistory.empty() && clearedHistory.empty()) ||
                              (tool == Action::redo && document().redoHistory.empty());
        canvas.icon(glyph, button.x + button.w / 2, button.y + button.h / 2,
                    disabled ? ink.muted : (accented ? ink.accent : ink.text));
    }
    if (focusMode) return;
    const auto leftEnd = toolbarRect(lastLeftToolbarButton());
    if (!minimalTopBar && toolbarTarget() == touchTarget) {
        canvas.fill({leftEnd.x - 6, 13, 1, 30}, ink.border);
        canvas.fill({toolbarRect(toolbarRightStart + 3).x - 6, 13, 1, 30}, ink.border);
    }

    const auto region = titleRegion();
    if (SDL_RectEmpty(&region)) return;
    if (inlineRename && inlineRename->inTitle) {
        drawDialogField(canvas, ink, titleRenameRect(), inlineRename->field, true, inlineRename->edited);
    } else {
        const auto name = titleNameRect();
        if (!tab().referenceDoc && hit(name)) {
            canvas.fill({name.x, name.y, name.w, name.h}, ink.hover);
        }
        SDL_RenderSetClipRect(canvas.renderer, &region);
        canvas.text(displayFileName(fs::u8path(tab().name())), name.x, 21, 17, ink.text);
        SDL_RenderSetClipRect(canvas.renderer, nullptr);
    }
}

void App::drawFormat(const Format& format, float x, int y)
{
    const std::string_view label(format.label);
    const std::string_view beginning(format.opening);
    const std::string_view ending(format.closing);
    const auto& ink = palette();

    if (beginning == "**" || beginning == "*" || beginning == "~~" || beginning == "`") {
        x += canvas.text(beginning, x, y, 16, ink.muted);
        x += canvas.text(label.substr(beginning.size(), label.size() - beginning.size() - ending.size()),
                         x, y, 16, ink.text, format.style);
        canvas.text(ending, x, y, 16, ink.muted);
    } else {
        canvas.text(label, x, y, 16, ink.accent, format.style);
    }
}

void App::drawSidebar()
{
    if (!sidebarVisible()) return;
    const auto& ink = palette();
    const int side = panelWidth();
    canvas.fill({0, topHeight, side, height - topHeight}, ink.panel);
    canvas.fill({side - 1, topHeight, 1, height - topHeight}, ink.border);
    if (panel == Panel::search) {
        drawSearch();
        return;
    }
    if (panel == Panel::files) {
        drawFileSidebar();
        return;
    }
    if (panel == Panel::writing) {
        drawWriting();
        return;
    }

    const bool showingOutline = panel == Panel::outline;
    const int itemHeight = showingOutline ? outlineRowHeight : rowHeight;
    const int listTop = topHeight + 10;
    const int listBottom = height - (showingOutline && showCounts ? outlineFooterHeight : 0);
    const SDL_Rect clip{0, listTop, side - 2, std::max(0, listBottom - listTop)};
    SDL_RenderSetClipRect(canvas.renderer, &clip);
    const auto& outline = showingOutline ? headings() : outlineCache;
    const auto count = showingOutline ? outline.size() : formats.size();
    if (showingOutline) {
        const int maxScroll = std::max(0, static_cast<int>(count) * itemHeight - clip.h);
        panelScroll = std::min(panelScroll, maxScroll);
    }
    if (count == 0) canvas.text("No headings", 16, listTop + 12, 16, ink.muted);
    for (std::size_t index = static_cast<std::size_t>(panelScroll / itemHeight); index < count; ++index) {
        const int y = listTop + static_cast<int>(index) * itemHeight - panelScroll;
        if (y >= listBottom) break;
        const SDL_Rect row{5, y, side - 11, itemHeight - 3};
        if (mouseY >= listTop && mouseY < listBottom && hit(row)) canvas.fill(row, ink.hover);
        if (showingOutline) {
            canvas.text(outline[index].title, 16 + (outline[index].level - 1) * 10, y + 9, 16, ink.text);
        } else {
            drawFormat(formats[index], 16, y + 16);
        }
    }
    SDL_RenderSetClipRect(canvas.renderer, nullptr);
    if (showingOutline && showCounts) drawOutlineFooter();
}

void App::drawWriting()
{
    updateWriting();
    drawWritingFooter();
    const auto& ink = palette();
    const int side = panelWidth();
    const int bottom = writingFooterTop();
    const SDL_Rect body{0, topHeight, side - 1, std::max(0, bottom - topHeight)};
    SDL_RenderSetClipRect(canvas.renderer, &body);

    canvas.text("Completion", 16, topHeight + 12, 14, ink.muted);
    const auto wordRow = writingWordRow();
    const std::string_view word = writing.word;
    const std::string_view completion = writing.completion;
    if (!completion.empty() && hit(wordRow)) canvas.fill(wordRow, ink.hover);
    if (word.empty()) {
        canvas.text("*", 16, wordRow.y + 11, 15, ink.muted);
    } else if (!completion.empty() && completion.substr(0, word.size()) == word) {
        const float prefixWidth = canvas.text(word, 16, wordRow.y + 8, 21, ink.muted);
        canvas.text(completion.substr(word.size()), 16 + prefixWidth, wordRow.y + 8, 21, ink.accent);
    } else {
        canvas.text(completion.empty() ? word : completion, 16, wordRow.y + 8, 21,
                    completion.empty() ? ink.text : ink.accent);
    }
    canvas.fill({12, writingViewTop - 5, side - 25, 1}, ink.border);
    for (std::size_t index = 0; index < writingViewIcons.size(); ++index) {
        const auto button = writingViewButton(index);
        const bool active = writingView == static_cast<WritingView>(index);
        if (active || hit(button)) canvas.fill(button, active ? ink.active : ink.hover);
        canvas.icon(writingViewIcons[index], button.x + button.w / 2, button.y + button.h / 2,
                    active ? ink.accent : ink.text);
    }

    const bool translating = writingView == WritingView::translation;
    const bool checking = writingView == WritingView::spelling;
    const bool available = translating ? translationDictionary->available(writingLanguage)
                         : checking ? !spellingDictionary || spellingDictionary->available(writingLanguage)
                                    : writingDictionary->available(writingLanguage);
    const SDL_Rect list{0, writingListTop, side - 1, std::max(0, bottom - writingListTop)};
    SDL_RenderSetClipRect(canvas.renderer, &list);
    const char* message = nullptr;
    if (!available) message = "Dictionary unavailable";
    else if (!word.empty() && writing.alternatives.empty()) {
        switch (writingView) {
        case WritingView::synonyms: message = "No synonyms"; break;
        case WritingView::translation: message = "No translations"; break;
        case WritingView::spelling:
            if (writing.spellingCorrect) message = *writing.spellingCorrect ? "Spelling looks correct" : "No corrections found";
            break;
        }
    }
    if (message) canvas.text(message, 16, writingListTop + 8, 15, ink.muted);

    panelScroll = std::min(panelScroll, sidebarScrollLimit());
    const SDL_Rect terms{0, list.y, list.w - 39, list.h};
    for (auto index = static_cast<std::size_t>(panelScroll / writingRowHeight); index < writing.alternatives.size(); ++index) {
        const int y = writingListTop + static_cast<int>(index) * writingRowHeight - panelScroll;
        if (y >= bottom) break;
        const SDL_Rect row{5, y, side - 11, writingRowHeight};
        const bool active = writing.highlighted == index;
        if (active || (mouseY >= writingListTop && mouseY < bottom && hit(row))) {
            canvas.fill(row, active ? ink.active : ink.hover);
        }
        if (translating) SDL_RenderSetClipRect(canvas.renderer, &terms);
        canvas.text(writing.alternatives[index], 16, y + 9, 16, active ? ink.accent : ink.text);
        if (translating) {
            SDL_RenderSetClipRect(canvas.renderer, &list);
            canvas.text(index < writing.englishTranslations ? "EN" : "DE", side - 29, y + 11, 12, ink.muted);
        }
    }
    SDL_RenderSetClipRect(canvas.renderer, nullptr);
}

void App::drawWritingFooter()
{
    const auto& ink = palette();
    const int side = panelWidth() - 1;
    const int top = writingFooterTop();
    canvas.fill({0, top, side, writingFooterHeight}, ink.top);
    canvas.fill({0, top, side, 1}, ink.border);
    for (std::size_t index = 0; index < writingLanguageLabels.size(); ++index) {
        const auto button = writingLanguageButton(index);
        const bool active = writingLanguages[index] == writingLanguage;
        if (active || hit(button)) canvas.fill(button, active ? ink.active : ink.hover);
        const auto label = writingLanguageLabels[index];
        canvas.text(label, button.x + (button.w - canvas.width(label, 13)) / 2, button.y + 12, 13,
                    active ? ink.accent : ink.text);
    }

    const auto folder = writingFolderButton();
    if (hit(folder)) canvas.fill(folder, ink.hover);
    canvas.icon(PhosphorIcons::Icon::books, folder.x + folder.w / 2, folder.y + folder.h / 2, ink.accent);
}

void App::drawWritingTooltip()
{
    auto target = writingFolderButton();
    std::string_view label;
    if (hit(target)) {
        label = "Dictionary Folder";
    } else {
        for (std::size_t index = 0; index < writingViewLabels.size(); ++index) {
            target = writingViewButton(index);
            if (!hit(target)) continue;
            label = writingViewLabels[index];
            break;
        }
    }
    if (label.empty()) return;

    const auto& ink = palette();
    const int tipWidth = static_cast<int>(std::ceil(canvas.width(label, 15))) + 22;
    const int x = std::clamp(target.x + (target.w - tipWidth) / 2, 6, panelWidth() - tipWidth - 6);
    const int y = target.y >= writingFooterTop() ? target.y - 33 : target.y + target.h + 2;
    const SDL_Rect tip{x, y, tipWidth, 29};
    canvas.fill(tip, ink.hover);
    canvas.text(label, x + 11, y + 5, 15, ink.text);
}

void App::drawOutlineFooter()
{
    const auto& ink = palette();
    const int width = panelWidth() - 1;
    const int top = height - outlineFooterHeight;
    canvas.fill({0, top, width, outlineFooterHeight}, ink.top);
    canvas.fill({0, top, width, 1}, ink.border);
    canvas.fill({width / 2, top + 11, 1, outlineFooterHeight - 22}, ink.border);

    const auto stats = document().statistics();
    const auto drawCount = [&](int center, const char* label, std::size_t count) {
        const auto value = std::string(label) + " " + std::to_string(count);
        canvas.text(value, center - canvas.width(value, 12) / 2, top + 9, 12, ink.muted);
    };
    drawCount(width / 4, "Words", stats.words);
    drawCount(width * 3 / 4, "Characters", stats.characters);
}
void App::drawFileSidebar()
{
    const auto rows = fileRows();
    const auto& ink = palette();
    const int side = panelWidth();
    constexpr std::array glyphs{PhosphorIcons::Icon::filePlus, PhosphorIcons::Icon::folder,
                                 PhosphorIcons::Icon::save, PhosphorIcons::Icon::stackMinus};
    constexpr std::array tooltips{"New document", "Open file or folder", "Save document", "Clear closed history"};
    constexpr std::array shortcuts{"", "O", "S", ""};
    const bool canClear = std::any_of(files.begin(), files.end(), [&](const auto& file) { return !openIndex(file); });
    int hovered = -1;
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        const auto rect = fileToolbarRect(i);
        if (hit(rect)) {
            if (i != clearHistoryButton || canClear) canvas.fill(rect, ink.hover);
            hovered = static_cast<int>(i);
        }
        canvas.icon(glyphs[i], rect.x + rect.w / 2, rect.y + rect.h / 2,
                    i == clearHistoryButton && !canClear ? ink.muted : ink.accent);
    }
    canvas.fill({12, fileListTop - 5, side - 24, 1}, ink.border);

    const auto activeRenameRow = renameRowIndex(rows);
    const auto add = addDocumentRect(rows.size());
    const SDL_Rect clip{0, fileListTop, side - 1, std::max(0, add.y - fileListTop)};
    SDL_RenderSetClipRect(canvas.renderer, &clip);



    for (std::size_t i = static_cast<std::size_t>(panelScroll / rowHeight); i < rows.size(); ++i) {
        const auto& item = rows[i];
        const int y = fileListTop + static_cast<int>(i) * rowHeight - panelScroll;
        if (y >= add.y) break;

        const SDL_Rect row{8, y + 2, side - 16, rowHeight - 5};
        const bool current = item.tab && *item.tab == activeTab;
        const auto& file = item.tab ? tabs[*item.tab].document.path : item.file;
        const bool selected = (selectedHistory && samePath(*selectedHistory, file)) ||
                              (pendingFileTap && item.refersTo(pendingFileTap->row));
        const bool mouseOver = mouseY >= fileListTop && mouseY < add.y && hit(row);
        if (current || selected || item.tab) {
            canvas.fill(row, current ? ink.selection : selected ? ink.active : ink.openTab);
            if (current || selected) canvas.fill({row.x, row.y, 3, row.h}, ink.indicator);
        } else if (mouseOver) {
            canvas.fill(row, ink.hover);
        }

        const auto state = fileRowStatus(item);
        const int stateX = fileRowStatusX(state);
        const int right = stateX - 6;
        const SDL_Rect labelClip{16, std::max(fileListTop, row.y), right - 16,
                                 std::max(0, std::min(add.y, row.y + row.h) - std::max(fileListTop, row.y))};
        if (activeRenameRow && *activeRenameRow == i) {
            SDL_RenderSetClipRect(canvas.renderer, &clip);
            drawDialogField(canvas, ink, renameFieldRect(i, item), inlineRename->field, true, inlineRename->edited);
            SDL_RenderSetClipRect(canvas.renderer, &clip);
        } else {
            SDL_RenderSetClipRect(canvas.renderer, &labelClip);
            const auto* draft = item.tab ? nullptr : draftHistory(item.file);
            const auto* openTab = item.tab ? &tabs[*item.tab] : nullptr;
            auto name = displayFileName(openTab ? fs::u8path(openTab->name()) :
                                       draft ? fs::u8path(draft->temporaryName) : item.file);
            if (openTab && openTab->dirty()) name += " •";
            canvas.text(name, 16, y + 16, 16, item.tab || selected ? ink.text : ink.muted,
                        current ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL);
            SDL_RenderSetClipRect(canvas.renderer, &clip);
        }
        const SDL_Rect close{side - 56, row.y + (row.h - touchTarget) / 2, touchTarget, touchTarget};
        if (!state.empty()) canvas.text(state, stateX, y + 19, 12, ink.accent);
        if (mouseOver && hit(close)) canvas.fill(close, ink.active);
        canvas.icon(PhosphorIcons::Icon::close, close.x + close.w / 2, close.y + close.h / 2, ink.muted);
    }
    SDL_RenderSetClipRect(canvas.renderer, nullptr);
    const bool addHovered = hit(add);
    if (addHovered) canvas.fill(add, ink.hover);
    canvas.icon(PhosphorIcons::Icon::plus, add.x + add.w / 2, add.y + add.h / 2, ink.accent);

    if (hovered >= 0 || addHovered) {
        const auto rect = addHovered ? add : fileToolbarRect(static_cast<std::size_t>(hovered));
        const auto label = addHovered ? shortcutTooltip("New unsaved tab", "N")
                                      : shortcutTooltip(tooltips[hovered], shortcuts[hovered]);
        const auto popupWidth = static_cast<int>(std::ceil(canvas.width(label, 15))) + 20;
        const int x = std::min(rect.x, side - popupWidth - 4);
        const int y = addHovered ? rect.y - 31 : rect.y + rect.h + 3;
        canvas.fill({x, y, popupWidth, 28}, ink.hover);
        canvas.text(label, x + 10, y + 3, 15, ink.text);
    }
}

void App::drawDocument()
{
    const auto& ink = palette();
    const auto area = writingColumn();
    const auto activeRow = document().rowAt(document().cursor);
    const auto offset = document().cursor - document().lines[activeRow];
    const bool checkSpelling = writingView == WritingView::spelling;
    const int limit = editorScrollLimit();
    tab().scrollY = std::clamp(tab().scrollY, 0, limit);
    if (revealCursor) {
        const auto active = layout(activeRow);
        const auto visualRow = active.caretRow(offset, tab().caretAtWrapEnd);
        const int cursorY = lineTop(activeRow) + active.top(visualRow);
        tab().scrollY = std::clamp(tab().scrollY, std::max(0, cursorY + active.height(visualRow) - area.h), cursorY);
        revealCursor = false;
    }

    const auto& doc = document();
    SDL_RenderSetClipRect(canvas.renderer, &area);
    auto row = hitRow(area.y);
    int top = area.y + lineTop(row) - tab().scrollY;
    for (; row < document().lines.size() && top < area.y + area.h; ++row) {
        const auto wrapped = layout(row);
        const auto start = doc.lines[row];
        const auto& comments = doc.commentRanges[row];
        const bool heading = !doc.codeLines[row] &&
                             (comments.empty() || comments.front().first != 0) && headingLevel(doc.line(row));
        auto misspelled = checkSpelling ? spellingWords(row, wrapped.spellingExcluded) : TextRanges{};
        if (!misspelled.empty()) {
            auto& dictionary = spelling();
            if (!dictionary.available(writingLanguage)) misspelled.clear();
            else {
                const auto source = document().line(row);
                misspelled.erase(std::remove_if(misspelled.begin(), misspelled.end(), [&](const auto& range) {
                    return dictionary.correct(source.substr(range.first, range.second - range.first), writingLanguage);
                }), misspelled.end());
            }
        }
        const auto activeVisual = row == activeRow ? wrapped.caretRow(offset, tab().caretAtWrapEnd)
                                                     : wrapped.rows.size();
        const auto first = wrapped.rowAt(area.y - top);
        for (auto visual = first; visual < wrapped.rows.size(); ++visual) {
            const int y = top + wrapped.top(visual);
            if (y >= area.y + area.h) break;
            auto& line = wrapped.rows[visual];
            const int height = wrapped.height(visual);
            const int x = area.x;
            const int textY = y + (height - wrapped.rowHeight) / 2;

            for (const auto& span : line.spans) {
                if (span.highlighted) {
                    canvas.fill({x + static_cast<int>(span.left), textY + 2,
                                 static_cast<int>(std::ceil(span.width)), line.size + 5}, ink.selection);
                }
            }
            const auto begin = start + line.begin;
            const auto end = start + line.end;
            const bool last = visual + 1 == wrapped.rows.size();
            if (document().hasSelection() && document().selectionStart() <= end &&
                document().selectionEnd() > begin) {
                const auto a = std::max(begin, document().selectionStart()) - start;
                const auto b = std::min(end, document().selectionEnd()) - start;
                const bool newline = last && document().selectionEnd() > end;
                if (a < b || newline) {
                    const int left = static_cast<int>(std::floor(line.pixel(a)));
                    const int right = static_cast<int>(std::ceil(line.pixel(b)));
                    canvas.fill({x + left, y, std::max(2, right - left + (newline ? 8 : 0)), height}, ink.selection);
                }
            }

            if (line.rule) {
                const int ruleStart = mode == Mode::edit ? static_cast<int>(std::ceil(line.width)) + 8 : 0;
                if (ruleStart < area.w) canvas.fill({x + ruleStart, y + height / 2, area.w - ruleStart, 1}, ink.border);
            }
            if (line.quote) canvas.fill({x, y + 3, 2, height - 6}, ink.accent);
            for (const auto& span : line.spans) {
                const auto shade = span.tone == Tone::text ? (heading ? ink.heading : ink.text)
                                 : span.tone == Tone::accent ? ink.accent : ink.muted;
                line.canvas.text(span.visible(), x + span.left, textY, line.size, shade, span.style);
            }
            if (!misspelled.empty()) {
                const int underlineY = std::min(y + height - Canvas::spellingWaveHeight, textY + line.size + 4);
                for (const auto& [first, last] : misspelled) {
                    const auto from = std::max(first, line.begin);
                    const auto to = std::min(last, line.end);
                    if (from >= to) continue;
                    const int left = x + static_cast<int>(std::floor(line.pixel(from)));
                    const int right = x + static_cast<int>(std::ceil(line.pixel(to)));
                    canvas.spellingWave(left, right, underlineY);
                }
            }
            if (line.checkbox) {
                const auto box = *line.checkbox;
                const auto icon = box.checked ? PhosphorIcons::Icon::checkCircle : PhosphorIcons::Icon::circle;
                canvas.icon(icon, x + static_cast<int>(std::lround(box.centerX)), y + height / 2, ink.accent, box.size);
            }
            if (visual == activeVisual && !searchFocused && !settings && !inlineRename && !doc.hasSelection()) {
                const int cursorX = static_cast<int>(std::lround(line.pixel(offset)));
                SDL_Rect caret{x + cursorX, textY + 1, 2, std::max(10, line.size + 3)};
                canvas.fill(caret, ink.accent);
                SDL_SetTextInputRect(&caret);
            }
        }
        top += wrapped.height();
    }
    SDL_RenderSetClipRect(canvas.renderer, nullptr);
    const auto track = scrollbarTrack();
    if (limit > 0 && !SDL_RectEmpty(&track)) {
        const auto thumb = scrollbarThumb(track, limit);
        const bool active = scrollbarGrab || hit(track);
        const int thickness = active ? 12 : 8;
        canvas.fill({track.x + (track.w - 8) / 2, track.y, 8, track.h}, ink.hover);
        canvas.fill({thumb.x + (thumb.w - thickness) / 2, thumb.y, thickness, thumb.h},
                    active ? ink.indicator : ink.muted);
    }
}
void App::drawSearch()
{
    const auto& ink = palette();
    const auto field = searchField();
    canvas.fill(field, searchFocused ? ink.selection : ink.border);
    canvas.fill({field.x + 1, field.y + 1, field.w - 2, field.h - 2}, ink.background);
    canvas.icon(PhosphorIcons::Icon::search, field.x + 17, field.y + field.h / 2, ink.muted);
    const auto input = searchInputRect();
    SDL_RenderSetClipRect(canvas.renderer, &input);
    const auto layout = queryLayout(canvas, query);
    const auto caretOffset = querySelected ? query.size() : queryCaret;
    const auto x = queryTextX(layout, input, caretOffset, querySelected);
    if (searchFocused && querySelected) {
        canvas.fill({static_cast<int>(x), input.y + 9, static_cast<int>(std::ceil(layout.width)), 22}, ink.selection);
    }
    for (const auto& span : layout.spans) {
        if (x + span.left + span.width >= input.x && x + span.left < input.x + input.w) {
            canvas.text(span.visible(), x + span.left, field.y + 12, 16, ink.text);
        }
    }
    if (query.empty()) canvas.text("Find in document", input.x, field.y + 12, 16, ink.muted);
    if (searchFocused && !settings && !querySelected) {
        SDL_Rect caret{static_cast<int>(x + layout.pixel(caretOffset)), input.y + 10, 2, 20};
        canvas.fill(caret, ink.accent);
        SDL_SetTextInputRect(&caret);
    }
    SDL_RenderSetClipRect(canvas.renderer, nullptr);

    if (query.empty()) return;
    const auto count = matches.size();
    const std::string summary = count == 0 ? "No matches" : std::to_string(count) + (count == 1 ? " match" : " matches");
    canvas.text(summary, 14, field.y + field.h + 8, 14, ink.muted);
    canvas.fill({12, searchListTop - 5, panelWidth() - 24, 1}, ink.border);

    const SDL_Rect viewport{0, searchListTop, panelWidth() - 1, height - searchListTop};
    SDL_RenderSetClipRect(canvas.renderer, &viewport);
    for (auto index = static_cast<std::size_t>(panelScroll / searchRowHeight); index < count; ++index) {
        const int y = searchListTop + static_cast<int>(index) * searchRowHeight - panelScroll;
        if (y >= height) break;
        const SDL_Rect row{8, y + 2, panelWidth() - 16, searchRowHeight - 4};
        if (activeMatch == index) canvas.fill(row, ink.selection);
        else if (mouseY >= searchListTop && hit(row)) canvas.fill(row, ink.hover);
        else canvas.fill({row.x + 6, row.y + row.h, row.w - 12, 1}, ink.border);

        const std::string line = "Line " + std::to_string(document().rowAt(matches[index]) + 1);
        const int lineX = row.x + row.w - 10 - static_cast<int>(std::ceil(canvas.width(line, 13)));
        canvas.text(line, lineX, y + 9, 13, ink.muted);
        const SDL_Rect title{16, std::max(y + 6, searchListTop), std::max(0, lineX - 25),
                             std::max(0, y + 33 - std::max(y + 6, searchListTop))};
        SDL_RenderSetClipRect(canvas.renderer, &title);
        std::size_t titleEnd = std::min<std::size_t>(query.size(), 96);
        while (titleEnd < query.size() && utf8Continuation(query[titleEnd])) --titleEnd;
        canvas.text(std::string_view(query).substr(0, titleEnd), 16, y + 6, 17, ink.text, TTF_STYLE_BOLD);
        SDL_RenderSetClipRect(canvas.renderer, &viewport);
        drawSearchContext(matches[index], y + 34, row.w - 16);
        SDL_RenderSetClipRect(canvas.renderer, &viewport);
    }
    SDL_RenderSetClipRect(canvas.renderer, nullptr);
}

void App::drawSearchContext(std::size_t match, int y, int width)
{
    const auto& ink = palette();
    const auto row = document().rowAt(match);
    const auto begin = document().lines[row];
    const auto end = begin + document().line(row).size();
    const auto matchEnd = match + query.size();
    const auto text = std::string_view(document().text);

    auto left = match;
    auto right = match;
    for (int i = 0; i < 24 && left > begin; ++i) left = document().previous(left);
    for (int i = 0; i < 80 && right < end; ++i) right = document().next(right);
    while (left < match && canvas.width(text.substr(left, match - left), 14) > width / 3) {
        left = document().next(left);
    }

    const int top = std::max(y, searchListTop);
    const SDL_Rect clip{16, top, width, std::max(0, y + 24 - top)};
    SDL_RenderSetClipRect(canvas.renderer, &clip);
    float x = 16;
    if (left > begin) x += canvas.text("…", x, y, 14, ink.muted);
    x += canvas.text(text.substr(left, match - left), x, y, 14, ink.muted);
    x += canvas.text(text.substr(match, std::min(right, matchEnd) - match), x, y, 14, ink.accent);
    const float edge = static_cast<float>(clip.x + clip.w);
    const float ellipsis = canvas.width("…", 14);
    if (right > matchEnd) {
        if (right < end || x + canvas.width(text.substr(matchEnd, right - matchEnd), 14) > edge) {
            while (right > matchEnd && x + canvas.width(text.substr(matchEnd, right - matchEnd), 14) + ellipsis > edge) {
                right = document().previous(right);
            }
        }
        x += canvas.text(text.substr(matchEnd, right - matchEnd), x, y, 14, ink.muted);
    }
    if (right < end && x + ellipsis <= edge) canvas.text("…", x, y, 14, ink.muted);
}

void App::drawEditorWidth(bool overPopup)
{
    const auto& ink = palette();
    const auto row = settingsRow(editorWidthSetting);
    const auto field = editorWidthField();
    const auto button = editorWidthToggle();
    const bool editing = editorWidthInput.has_value();
    const bool invalid = editing && !parseEditorWidth(editorWidthInput->text);
    if ((overPopup && hit(row)) || settingsFocus == editorWidthSetting) canvas.fill(row, ink.hover);
    canvas.text("Editor width", row.x + 5, row.y + 12, 16, ink.text);

    if (editing) {
        const auto range = std::to_string(minEditorWidth) + "–" + std::to_string(maxEditorWidth);
        canvas.text(range, field.x - 9 - canvas.width(range, 13), row.y + 14, 13, invalid ? ink.error : ink.muted);
    }
    canvas.fill(field, invalid ? ink.error : editing ? ink.indicator : ink.border);
    canvas.fill({field.x + 1, field.y + 1, field.w - 2, field.h - 2}, ink.background);
    const auto value = editing ? editorWidthInput->text : fullEditorWidth ? "Full width" : std::to_string(editorWidth);
    const int textX = field.x + 8;
    if (editing) {
        auto layout = fieldLayout(canvas, *editorWidthInput);
        if (editorWidthInput->hasSelection()) {
            const int left = static_cast<int>(std::floor(layout.pixel(editorWidthInput->selectionStart())));
            const int right = static_cast<int>(std::ceil(layout.pixel(editorWidthInput->selectionEnd())));
            canvas.fill({textX + left, field.y + 5, right - left + 2, 20}, ink.selection);
        } else {
            const int x = textX + static_cast<int>(std::lround(layout.pixel(editorWidthInput->cursor)));
            SDL_Rect caret{x, field.y + 6, 2, 18};
            canvas.fill(caret, ink.indicator);
            SDL_SetTextInputRect(&caret);
        }
    }
    canvas.text(value, textX, field.y + 4, 16, ink.text);
    if (editing || !fullEditorWidth) canvas.text("px", field.x + field.w - 22, field.y + 6, 13, ink.muted);

    const SDL_Rect frame{button.x + 4, field.y, button.w - 8, field.h};
    const bool hovered = overPopup && hit(button);
    canvas.fill(frame, fullEditorWidth ? ink.indicator : ink.border);
    canvas.fill({frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2},
                fullEditorWidth ? ink.selection : hovered ? ink.hover : ink.background);
    canvas.icon(PhosphorIcons::Icon::alignCenterHorizontalSimple, button.x + button.w / 2,
                button.y + button.h / 2, fullEditorWidth ? ink.accent : ink.text);
}


void App::drawColorSetting(std::size_t index, bool overPopup)
{
    const auto& ink = palette();
    constexpr std::array colorLabels{"Background", "Text", "Highlight"};
    const auto row = settingsRow(colorSettings + index);
    const auto field = hexField(index);
    const auto target = swatch(index);
    const SDL_Rect sample{target.x + 7, target.y + 8, target.w - 14, target.h - 16};
    const bool editing = colorInput == colorRoles[index];
    const auto draft = editing ? parseHexColor(colorDraft) : std::nullopt;
    const auto seed = draft.value_or(themeColors()[colorRoles[index]]);
    if ((overPopup && hit(row)) || settingsFocus == static_cast<SettingsRow>(colorSettings + index)) canvas.fill(row, ink.hover);
    canvas.text(colorLabels[index], row.x + 5, row.y + 12, 16, ink.text);

    canvas.fill(field, editing ? ink.indicator : ink.border);
    canvas.fill({field.x + 1, field.y + 1, field.w - 2, field.h - 2}, ink.background);
    const auto value = editing ? colorDraft : colorHex(seed);
    const auto length = static_cast<int>(std::ceil(canvas.width(value, 15)));
    if (editing && colorSelected) canvas.fill({field.x + 7, field.y + 6, length + 2, 19}, ink.selection);
    canvas.text(value, field.x + 7, field.y + 4, 15, editing && !draft ? ink.muted : ink.text);
    if (editing && !colorSelected) {
        SDL_Rect caret{field.x + 8 + length, field.y + 6, 2, 18};
        canvas.fill(caret, ink.indicator);
        SDL_SetTextInputRect(&caret);
    }

    canvas.fill(sample, overPopup && hit(target) ? ink.indicator : ink.border);
    canvas.fill({sample.x + 2, sample.y + 2, sample.w - 4, sample.h - 4}, seed);
}


std::string fitSettingsLabel(Canvas& canvas, std::string_view text, int size, int style, float width)
{
    if (canvas.width(text, size, style) <= width) return std::string(text);

    while (!text.empty()) {
        std::size_t end = text.size() - 1;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
        text.remove_suffix(text.size() - end);
        auto shortened = std::string(text) + "…";
        if (canvas.width(shortened, size, style) <= width) return shortened;
    }
    return {};
}

void App::drawSettings()
{
    const auto& ink = palette();
    const auto popup = settingsRect();
    const auto& page = settingsLayout();
    canvas.fill({popup.x - 1, popup.y - 1, popup.w + 2, popup.h + 2}, ink.border);
    canvas.fill(popup, ink.panel);
    const SDL_Rect body{popup.x, popup.y + settingsRowTop, popup.w, popup.h - settingsRowTop - 4};
    SDL_RenderSetClipRect(canvas.renderer, &body);

    if (settingsDropdown) {
        const auto menu = dropdownMenu();
        const int count = dropdownCount(*settingsDropdown);
        const int selected = dropdownSelection(*settingsDropdown);
        SDL_RenderSetClipRect(canvas.renderer, &menu);
        for (int i = dropdownScroll / touchTarget; i < count; ++i) {
            const SDL_Rect row{menu.x, menu.y + i * touchTarget - dropdownScroll, menu.w, touchTarget};
            if (row.y >= menu.y + menu.h) break;
            const bool checked = i == selected;
            const bool focused = dropdownFocus == i;
            canvas.fill(row, checked || focused ? ink.selection : hit(menu) && hit(row) ? ink.hover : ink.background);
            const int style = checked ? TTF_STYLE_BOLD : TTF_STYLE_NORMAL;
            const auto label = fitSettingsLabel(canvas, dropdownLabel(*settingsDropdown, i), 16, style, row.w - 48.f);
            canvas.text(label, row.x + 12, row.y + 13, 16, ink.text, style);
            if (checked) {
                const int x = row.x + row.w - 23;
                const int y = row.y + row.h / 2;
                const SDL_Point check[]{{x - 5, y}, {x - 1, y + 4}, {x + 6, y - 4}};
                const SDL_Point stroke[]{{x - 5, y + 1}, {x - 1, y + 5}, {x + 6, y - 3}};
                canvas.color(ink.text);
                SDL_RenderDrawLines(canvas.renderer, check, SDL_arraysize(check));
                SDL_RenderDrawLines(canvas.renderer, stroke, SDL_arraysize(stroke));
            }
        }
    } else {
        const bool overPopup = !colorPicker && hit(body);
        for (auto index = static_cast<std::size_t>(page.first); index < page.end; ++index) {
            const auto row = static_cast<SettingsRow>(index);
            const auto rect = settingsRow(index);
            if (row == editorWidthSetting) {
                drawEditorWidth(overPopup);
                continue;
            }
            if (row >= colorSettings && row < resetColorsSetting) {
                drawColorSetting(index - colorSettings, overPopup);
                continue;
            }

            const auto label = settingsLabel(row);
            const bool hovered = overPopup && hit(rect);
            const bool focused = settingsFocus == row;
            if (row == themeSetting || row == fontSetting || row == autosaveSetting) {
                SDL_Rect field{rect.x, rect.y + 3, rect.w, rect.h - 6};
                if (row == fontSetting) {
                    const auto button = fontFolderButton();
                    const bool folderHovered = overPopup && hit(button);
                    field.w -= button.w + 6;
                    canvas.fill(button, folderHovered ? ink.indicator : ink.muted);
                    canvas.fill({button.x + 1, button.y + 1, button.w - 2, button.h - 2},
                                folderHovered ? ink.hover : ink.background);
                    canvas.icon(PhosphorIcons::Icon::folder, button.x + button.w / 2,
                                button.y + button.h / 2, ink.accent);
                }
                const bool fieldActive = (overPopup && hit(field)) || focused;
                canvas.fill(field, fieldActive ? ink.indicator : ink.muted);
                canvas.fill({field.x + 1, field.y + 1, field.w - 2, field.h - 2},
                            fieldActive ? ink.hover : ink.background);
                const int selected = dropdownSelection(row);
                const auto value = fitSettingsLabel(canvas, selected < 0 ? "Custom font" : dropdownLabel(row, selected),
                                                    15, TTF_STYLE_NORMAL, field.w - 60.f - canvas.width(label, 16));
                canvas.text(label, field.x + 10, rect.y + 12, 16, ink.text);
                canvas.text(value, field.x + field.w - 39 - canvas.width(value, 15), rect.y + 12, 15, ink.text);
                canvas.icon(PhosphorIcons::Icon::down, field.x + field.w - 18, rect.y + rect.h / 2, ink.muted);
                continue;
            }

#ifdef _WIN32
            const bool informational = false;
#else
            const bool informational = row == fileDialogSetting || (!fullscreenAvailable && row == fullscreenSetting);
#endif
            if (!informational && (focused || hovered)) canvas.fill(rect, ink.hover);
            const bool accented = row == resetColorsSetting || row == versionSetting;
            const auto shade = informational ? ink.muted : accented ? ink.accent : ink.text;
#ifdef __SWITCH__
            if (row == keyboardSetting) {
                const int x = rect.x + 7, y = rect.y + 14;
                canvas.color(ink.accent);
                const SDL_Rect outline{x, y, 24, 16};
                SDL_RenderDrawRect(canvas.renderer, &outline);
                for (int line = 0; line < 2; ++line)
                    for (int key = 0; key < 5; ++key)
                        canvas.fill({x + 3 + key * 4, y + 3 + line * 4, 2, 2}, ink.accent);
                canvas.fill({x + 6, y + 11, 12, 2}, ink.accent);
                canvas.text(label, x + 34, rect.y + 12, 16, shade);
                const auto* state = switchKeyboard.connected() ? "Connected" :
                                    switchKeyboard.available() ? "Disconnected" :
                                    switchKeyboard.needsSetup() ? "Setup required" : "Unavailable";
                canvas.text(state, rect.x + rect.w - canvas.width(state, 14) - 6, rect.y + 13, 14, ink.muted);
                continue;
            }
#endif
            canvas.text(label, rect.x + 5, rect.y + 12, 16, shade);
            if (row == versionSetting) {
                constexpr std::string_view destination = "GitHub";
                canvas.text(destination, rect.x + rect.w - canvas.width(destination, 14) - 6, rect.y + 13, 14, ink.muted);
            } else if (row == minimalTopBarSetting || row == focusSetting || row == fullscreenSetting) {
                const auto* key = row == minimalTopBarSetting ? "F9" : row == focusSetting ? "F10" : "F11";
                canvas.text(key, rect.x + rect.w - canvas.width(key, 14) - 6, rect.y + 13, 14, ink.muted);
            } else if (settingsPage == SettingsPage::root || row == welcomeSetting ||
                       row == shortcutsSetting || row == creditsSetting) {
                canvas.icon(PhosphorIcons::Icon::arrowRight, rect.x + rect.w - 18, rect.y + rect.h / 2, ink.muted);
            }
        }
    }
    SDL_RenderSetClipRect(canvas.renderer, nullptr);

    canvas.fill({popup.x + 1, popup.y + 1, popup.w - 2, touchTarget}, ink.panel);
    const bool canGoBack = settingsDropdown || (settingsPage != SettingsPage::root && settingsPage != SettingsPage::onigiri);
    if (canGoBack) {
        const auto back = settingsBackRect();
        if (hit(back)) canvas.fill(back, ink.hover);
        canvas.icon(PhosphorIcons::Icon::arrowLeft, back.x + back.w / 2, back.y + back.h / 2, ink.accent);
    }
    const auto title = settingsDropdown ? settingsLabel(*settingsDropdown) : page.title;
    canvas.text(title, popup.x + (canGoBack ? touchTarget + 12 : 16), popup.y + 12, 17, ink.text, TTF_STYLE_BOLD);
    drawPopupClose(popup);
    if (const int limit = settingsScrollLimit(); limit > 0) {
        const int track = popup.h - settingsRowTop - 8;
        const int thumb = track * track / (track + limit);
        const int y = popup.y + settingsRowTop + activeSettingsScroll() * (track - thumb) / limit;
        canvas.fill({popup.x + popup.w - 6, y, 3, thumb}, ink.muted);
    }

    if (settingsPage == SettingsPage::editor && !settingsDropdown && !colorPicker &&
        hit(body) && hit(fontFolderButton())) {
        constexpr std::string_view label = "Open folder for custom fonts";
        const auto button = fontFolderButton();
        const int tipWidth = static_cast<int>(std::ceil(canvas.width(label, 15))) + 20;
        const SDL_Rect tip{button.x + button.w - tipWidth, button.y + button.h + 4, tipWidth, 28};
        canvas.fill(tip, ink.hover);
        canvas.text(label, tip.x + 10, tip.y + 6, 15, ink.text);
    }

    if (colorPicker) {
        const auto first = pickerCell(0);
        const SDL_Rect frame{first.x - 12, first.y - 50, 6 * touchTarget + 24, 4 * touchTarget + 62};
        canvas.fill(frame, ink.border);
        canvas.fill({frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2}, ink.panel);
        canvas.text("Choose a color", first.x, frame.y + 10, 17, ink.text);
        drawPopupClose(frame);
        for (int i = 0; i < static_cast<int>(pickerColors.size()); ++i) {
            const auto cell = pickerCell(i);
            canvas.fill({cell.x + 2, cell.y + 2, cell.w - 4, cell.h - 4},
                        i == colorChoice || hit(cell) ? ink.indicator : ink.border);
            canvas.fill({cell.x + 6, cell.y + 6, cell.w - 12, cell.h - 12}, *parseHexColor(pickerColors[i]));
        }
    }
}

constexpr int removedDraftRowHeight = 38;
constexpr int removedDraftHeaderHeight = 52;
constexpr int removedDraftFooterHeight = 60;

int App::removedDraftRows() const
{
    return std::max(1, (height - fileListTop - removedDraftHeaderHeight - removedDraftFooterHeight - 12) /
                       removedDraftRowHeight);
}

SDL_Rect App::removedDraftReportRect() const
{
    const int popupWidth = std::min(width - 24, 470);
    const int x = std::clamp(fileToolbarRect(clearHistoryButton).x, 12, width - popupWidth - 12);
    const int rows = std::min(removedDraftRows(), static_cast<int>(removedDrafts.size()));
    return {x, fileListTop, popupWidth, removedDraftHeaderHeight + rows * removedDraftRowHeight + removedDraftFooterHeight};
}

SDL_Rect App::removedDraftReportButton(std::size_t index) const
{
    const auto box = removedDraftReportRect();
    const int y = box.y + box.h - touchTarget - 6;
    if (index == 2) return {box.x + box.w - 112, y, 100, touchTarget};
    return {box.x + 12 + static_cast<int>(index) * touchTarget, y, touchTarget, touchTarget};
}

void App::shiftRemovedDraftPage(int direction)
{
    const int rows = removedDraftRows();
    const int last = (static_cast<int>(removedDrafts.size()) - 1) / rows;
    removedDraftPage = std::clamp(removedDraftPage + direction, 0, last);
}

bool App::clickRemovedDraftReport()
{
    if (removedDrafts.empty()) return false;
    const auto box = removedDraftReportRect();
    if (!hit(box)) {
        removedDrafts.clear();
        return false;
    }
    if (hit(popupCloseRect(box))) removedDrafts.clear();
    else if (hit(removedDraftReportButton(0))) shiftRemovedDraftPage(-1);
    else if (hit(removedDraftReportButton(1))) shiftRemovedDraftPage(1);
    else if (hit(removedDraftReportButton(2)) && !clearedHistory.empty()) undoHistoryRemoval();
    return true;
}

void App::drawRemovedDraftReport()
{
    shiftRemovedDraftPage(0);
    const auto box = removedDraftReportRect();
    const auto& ink = palette();
    canvas.fill({box.x - 1, box.y - 1, box.w + 2, box.h + 2}, ink.border);
    canvas.fill(box, ink.panel);
    canvas.text("Temporary drafts removed", box.x + 14, box.y + 13, 18, ink.text, TTF_STYLE_BOLD);
    drawPopupClose(box);
    const int rows = removedDraftRows();
    const int first = removedDraftPage * rows;
    const int end = std::min(first + rows, static_cast<int>(removedDrafts.size()));
    for (int i = first; i < end; ++i) {
        const auto& draft = removedDrafts[i];
        const auto name = displayFileName(fs::u8path(draft.temporaryName));
        const int y = box.y + removedDraftHeaderHeight + (i - first) * removedDraftRowHeight;
        const bool available = draftHistory(draft.file) != nullptr;
        const auto* label = available ? "Pending deletion" : "Deleted";
        const int labelX = box.x + box.w - 14 - static_cast<int>(std::ceil(canvas.width(label, 13)));
        const SDL_Rect nameClip{box.x + 14, y, labelX - box.x - 24, removedDraftRowHeight};
        canvas.fill({box.x + 14, y, box.w - 28, 1}, ink.border);
        SDL_RenderSetClipRect(canvas.renderer, &nameClip);
        canvas.text(name, nameClip.x, y + 7, 16, ink.text);
        SDL_RenderSetClipRect(canvas.renderer, nullptr);
        canvas.text(label, labelX, y + 9, 13, available ? ink.accent : ink.muted);
    }
    if (static_cast<int>(removedDrafts.size()) > rows) {
        const std::array glyphs{PhosphorIcons::Icon::arrowLeft, PhosphorIcons::Icon::arrowRight};
        const std::array enabled{removedDraftPage > 0, end < static_cast<int>(removedDrafts.size())};
        for (std::size_t i = 0; i < glyphs.size(); ++i) {
            const auto button = removedDraftReportButton(i);
            if (enabled[i] && hit(button)) canvas.fill(button, ink.hover);
            canvas.icon(glyphs[i], button.x + button.w / 2, button.y + button.h / 2,
                        enabled[i] ? ink.text : ink.muted);
        }
        const auto counter = std::to_string(first + 1) + "–" + std::to_string(end) + " / " +
                             std::to_string(removedDrafts.size());
        const auto next = removedDraftReportButton(1);
        canvas.text(counter, next.x + next.w + 4, next.y + 13, 14, ink.muted);
    }
    const auto undo = removedDraftReportButton(2);
    if (!clearedHistory.empty()) canvas.fill(undo, ink.selection);
    canvas.text("Undo", undo.x + (undo.w - canvas.width("Undo", 16)) / 2, undo.y + 12, 16,
                clearedHistory.empty() ? ink.muted : ink.text);
}

void App::draw(bool present)
{
    syncViewport();
    const auto& ink = palette();
    canvas.color(ink.background);
    SDL_RenderClear(canvas.renderer);
    drawToolbar();
    drawSidebar();
    drawDocument();


    if (!status.empty() && Clock::now() >= statusDeadline) status.clear();
    if (!status.empty()) {
        const auto badgeWidth = std::min(width - 26, static_cast<int>(std::ceil(canvas.width(status, 16))) + 32);
        canvas.fill({width - badgeWidth - 12, topHeight + 11, badgeWidth, 34}, ink.panel);
        canvas.text(status, width - badgeWidth + 3, topHeight + 17, 16, tab().saveFailed ? ink.error : ink.text);
    }
    if (touchMenu && !settings) drawTouchMenu();
    if (settings) drawSettings();
    else if (!focusMode) {
        for (std::size_t i = 0; i < toolbar.size(); ++i) {
            const auto rect = toolbarRect(i);
            if (!hit(rect)) continue;
            const auto& button = toolbar[i];
            const auto label = button.action == Action::mode
                ? (mode == Mode::edit ? "Edit · Switch to Live" : "Live · Switch to Edit")
                : shortcutTooltip(button.name, button.shortcut, i < toolbarRightStart && button.action != Action::search);
            const int popupWidth = canvas.width(label, 15) + 22;
            const int left = std::clamp(rect.x, 6, std::max(6, width - popupWidth - 6));
            canvas.fill({left, topHeight + 4, popupWidth, 29}, ink.hover);
            canvas.text(label, left + 11, topHeight + 9, 15, ink.text);
            break;
        }
    }
    if (!settings && writingVisible()) drawWritingTooltip();
    if (!removedDrafts.empty()) drawRemovedDraftReport();
    if (present) SDL_RenderPresent(canvas.renderer);
}

void App::enableGamepads()
{
    if (SDL_WasInit(SDL_INIT_GAMECONTROLLER) || SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) return;
    for (int i = 0, count = SDL_NumJoysticks(); i < count; ++i) connectGamepad(i);
}

void App::connectGamepad(int index)
{
    if (!SDL_IsGameController(index) ||
        SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(index))) return;
    if (auto* controller = SDL_GameControllerOpen(index)) gamepads.emplace_back(controller, SDL_GameControllerClose);
}

void App::handleGamepadDevice(const SDL_Event& event)
{
    if (event.type == SDL_CONTROLLERDEVICEADDED) {
        connectGamepad(event.cdevice.which);
    } else if (event.type == SDL_CONTROLLERDEVICEREMOVED) {
        gamepads.erase(std::remove_if(gamepads.begin(), gamepads.end(), [&](const auto& controller) {
            return SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller.get())) == event.cdevice.which;
        }), gamepads.end());
    }
}

int App::run(const fs::path& initialFile, const fs::path& fontOverride)
{
#ifdef __SWITCH__
    enableGamepads();
    switchKeyboard.setForeground(appletGetFocusState() == AppletFocusState_InFocus);
#endif
    if (!canvas.font(22)) canvas = Canvas(canvas.renderer, systemFontPath());
    if (!canvas.font(22)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Could not load font",
                                 TTF_GetError(), window);
        return 1;
    }
    const auto settingsFile = settingsPath();
    std::error_code settingsError;
    const bool firstLaunch = !settingsFile.empty() && !fs::exists(settingsFile, settingsError) && !settingsError;
    refreshCustomFonts();
    applyEditorFont(0);
    loadSettings();
    if (!fontOverride.empty()) {
        Canvas custom(canvas.renderer, fontOverride);
        if (!custom.font(22)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Could not load font", TTF_GetError(), window);
            return 1;
        }
        editorTypeface.emplace(std::move(custom));
        editorFontOverride = true;
    }
    loadHistory(true);
    expireTemporaryDrafts(historyTime());
    if (firstLaunch) {
#ifndef __SWITCH__
        openReference(ReferenceDoc::welcome);
#endif
        saveSettings();
    }
    if (!initialFile.empty()) openPath(initialFile);
    resize();
    const std::unique_ptr<SDL_Cursor, decltype(&SDL_FreeCursor)> textCursor(
        SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_IBEAM), SDL_FreeCursor);
    const std::unique_ptr<SDL_Cursor, decltype(&SDL_FreeCursor)> taskCursor(
        SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND), SDL_FreeCursor);
    bool running = true;
    bool firstFrame = true;
    while (running) {
        SDL_Event event{};
        const bool selecting = dragging || (touch && touch->phase == TouchPhase::selecting);
        const bool dragOutside = selecting && !hit(editorArea());
        // Include keystrokes queued during startup in the first frame.
        const bool hasEvent = waitForInput(event, firstFrame ? 0 : waitTimeout(Clock::now()));
        if (hasEvent) {
            const auto eventDeadline = Clock::now() + 8ms;
            do {
                if (isCloseRequest(event)) {
                    running = !closeAll(true);
                    continue;
                }
                switch (event.type) {
                case SDL_WINDOWEVENT:
                    if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                        wheelZoomRemainder = 0;
                        stopDragging();
                        touch.reset();
                        touchTaps.reset();
                        pendingFileTap.reset();
                        writing.highlighted.reset();

                    } else if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED && themeMode == ThemeMode::automatic && !colorInput) {
                        updateTheme(true);
                    } else if (changesWindowGeometry(event.window.event)) {
                        resize();
                    }
                    break;
                case SDL_FINGERDOWN:
                case SDL_FINGERMOTION:
                case SDL_FINGERUP:
                    fingerEvent(event.tfinger, Clock::now());
                    break;
                case SDL_MOUSEMOTION:
                    if (touch || event.motion.which == SDL_TOUCH_MOUSEID) break;
                    mouseX = event.motion.x;
                    mouseY = event.motion.y;
                    if (scrollbarGrab) dragScrollbar();
                    else if (dragging) dragSelection();
                    if (textCursor) {
                        const bool overSearch = sidebarVisible() && panel == Panel::search && hit(searchField());
                        const auto modifiers = SDL_GetModState();
                        const bool webLinks = tab().referenceDoc || (modifiers & (KMOD_CTRL | KMOD_GUI));
                        const bool overAction = taskCursor && !settings && !dragging &&
                            (taskAtPointer().has_value() || (webLinks && !(modifiers & KMOD_SHIFT) && linkAtPointer(true)));
                        SDL_SetCursor(overAction ? taskCursor.get() :
                            (hit(editorArea()) || overSearch ? textCursor.get() : SDL_GetDefaultCursor()));
                    }
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (touch || event.button.which == SDL_TOUCH_MOUSEID) break;
                    pendingFileTap.reset();
                    touchTaps.reset();
                    mouseX = event.button.x;
                    mouseY = event.button.y;
                    if (event.button.button == SDL_BUTTON_LEFT) click(event.button.clicks);
                    else if (event.button.button == SDL_BUTTON_RIGHT && !settings) selectHistoryAtPointer();
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (touch || event.button.which == SDL_TOUCH_MOUSEID) break;
                    if (event.button.button == SDL_BUTTON_LEFT) {
                        if (scrollbarGrab) {
                            mouseY = event.button.y;
                            dragScrollbar();
                        }
                        if (dragging && (mouseX != event.button.x || mouseY != event.button.y)) {
                            mouseX = event.button.x;
                            mouseY = event.button.y;
                            dragSelection();
                        }
                        stopDragging();
                    }
                    break;
                case SDL_MOUSEWHEEL: mouseWheel(event.wheel); break;
                case SDL_RENDER_DEVICE_RESET:
                    canvas.clearTextures();
                    if (editorTypeface) editorTypeface->clearTextures();
                    break;
                case SDL_CONTROLLERDEVICEADDED:
                case SDL_CONTROLLERDEVICEREMOVED:
                    handleGamepadDevice(event);
                    break;
                case SDL_CONTROLLERBUTTONDOWN:
                    pendingFileTap.reset();
#ifdef __SWITCH__
                    if (event.cbutton.button == SDL_CONTROLLER_BUTTON_START) {
                        action(Action::onigiri);
                        break;
                    }
#endif
                    if (inlineRename) shortcut(dialogKey(event));
                    else if (settings) {
                        const auto key = dialogKey(event);
                        if (key.sym) settingsKey(key);
                    }
                    break;
                case SDL_KEYDOWN:
                    pendingFileTap.reset();
                    if (!event.key.repeat || (event.key.keysym.sym != SDLK_F9 &&
                        event.key.keysym.sym != SDLK_F10 && event.key.keysym.sym != SDLK_F11)) {
                        shortcut(event.key.keysym);
                    }
                    break;
                case SDL_KEYUP:
                    if (!(event.key.keysym.mod & (KMOD_CTRL | KMOD_GUI))) wheelZoomRemainder = 0;
                    if ((event.key.keysym.sym == SDLK_LSHIFT || event.key.keysym.sym == SDLK_RSHIFT) &&
                        !(event.key.keysym.mod & KMOD_SHIFT) && writing.highlighted && writingVisible() &&
                        !settings && !searchFocused) {
                        updateWriting();
                        if (writing.highlighted) applyWriting(writing.alternatives[*writing.highlighted]);
                    }
                    break;
                case SDL_TEXTINPUT:
                    touchMenu.reset();
                    if (inlineRename) {
                        inlineRename->field.replace(singleLine(event.text.text), Document::EditGroup::typing);
                        inlineRename->edited = Clock::now();
                    } else if (settings) {
                        if (editorWidthInput) inputEditorWidth(event.text.text);
                        else if (!colorPicker) inputColor(event.text.text);
                    } else if (searchFocused) addToQuery(event.text.text);
                    else insertText(event.text.text, Document::EditGroup::typing);
                    break;
                case SDL_DROPFILE: {
                    std::unique_ptr<char, decltype(&SDL_free)> path(event.drop.file, SDL_free);
                    if (path) openPath(fs::u8path(path.get()));
                    break;
                }
                }
            } while (running && Clock::now() < eventDeadline && waitForInput(event, 0));
        } else if (dragOutside) {
            dragSelection();
        }
        if (!running) break;
        const auto now = Clock::now();
        checkTouchHold(now);
        checkFileTap(now);
        checkSaveDeadlines(now);
        draw();
        firstFrame = false;
    }
    stopDragging();
    SDL_SetCursor(SDL_GetDefaultCursor());
    SDL_StopTextInput();
    return 0;
}

int run(int argc, char* argv[])
{
    fs::path fontPath;
    fs::path initialFile;
    for (int i = 1; i < argc; ++i) {
        const auto path = fs::u8path(argv[i]);
        if (isEditorFontFile(path)) fontPath = path;
        else initialFile = path;
    }
    const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("OniMD", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                         1280, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI), SDL_DestroyWindow);
    if (!window) return 1;
#ifdef __SWITCH__
    // Keep the editor open for physical typing. The Switch SDL driver opens
    // its inline system keyboard when text input is started.
    SDL_StopTextInput();
    SDL_EventState(SDL_TEXTINPUT, SDL_ENABLE);
    // Feed the gesture and dialog handlers from libnx without duplicate SDL events.
    hidInitializeTouchScreen();
    SDL_EventState(SDL_FINGERDOWN, SDL_IGNORE);
    SDL_EventState(SDL_FINGERMOTION, SDL_IGNORE);
    SDL_EventState(SDL_FINGERUP, SDL_IGNORE);
#else
    SDL_StartTextInput();
#endif
    if (auto* iconData = SDL_RWFromConstMem(onimdWindowIcon, sizeof onimdWindowIcon)) {
        const std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> icon(SDL_LoadBMP_RW(iconData, 1),
                                                                         SDL_FreeSurface);
        if (icon) SDL_SetWindowIcon(window.get(), icon.get());
    }
    SDL_SetWindowMinimumSize(window.get(), 600, 360);
    const std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
        SDL_CreateRenderer(window.get(), -1, 0), SDL_DestroyRenderer);
    if (!renderer) return 1;
    App app(window.get(), renderer.get());
    return app.run(initialFile, fontPath);
}

} // namespace

int main(int argc, char* argv[])
{
#ifdef __SWITCH__
    if (R_FAILED(romfsInit())) return 1;
    SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");
#endif
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::cerr << SDL_GetError() << '\n';
        return 1;
    }
    if (TTF_Init() < 0) {
        std::cerr << TTF_GetError() << '\n';
        SDL_Quit();
        return 1;
    }
    const int result = run(argc, argv);
    if (result != 0) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OniMD", SDL_GetError(), nullptr);
    }
    TTF_Quit();
    SDL_Quit();
#ifdef __SWITCH__
    romfsExit();
#endif
    return result;
}
