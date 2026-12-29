#include "spelling_dictionary.hpp"

#include <hunspell.hxx>

#include <algorithm>
#include <optional>
#include <unordered_map>

namespace {

namespace fs = std::filesystem;

bool hasFiles(const fs::path& base)
{
    std::error_code error;
    auto affix = base;
    affix += ".aff";
    auto words = base;
    words += ".dic";
    return fs::is_regular_file(affix, error) &&
           fs::is_regular_file(words, error);
}

std::string hunspellPath(const fs::path& base, const char* extension)
{
    auto path = base;
    path += extension;
    auto encoded = path.make_preferred().u8string();
#ifdef _WIN32
    if (encoded.compare(0, 4, "\\\\?\\") == 0) return encoded;
    if (encoded.compare(0, 2, "\\\\") == 0) return "\\\\?\\UNC\\" + encoded.substr(2);
    return "\\\\?\\" + encoded;
#else
    return encoded;
#endif
}

std::optional<std::string> toLatin1(std::string_view utf8)
{
    std::string result;
    result.reserve(utf8.size());
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        const auto first = static_cast<unsigned char>(utf8[i]);
        if (first < 0x80) {
            result += utf8[i];
        } else {
            if ((first != 0xc2 && first != 0xc3) || i + 1 == utf8.size()) return {};
            const auto next = static_cast<unsigned char>(utf8[++i]);
            if ((next & 0xc0) != 0x80) return {};
            result += static_cast<char>(((first & 0x03) << 6) | (next & 0x3f));
        }
    }
    return result;
}

std::string fromLatin1(std::string_view latin1)
{
    std::string result;
    for (const unsigned char byte : latin1) {
        if (byte < 0x80) result += static_cast<char>(byte);
        else {
            result += static_cast<char>(0xc0 | (byte >> 6));
            result += static_cast<char>(0x80 | (byte & 0x3f));
        }
    }
    return result;
}

struct Lexicon {
    std::unique_ptr<Hunspell> engine;
    bool latin1 = false;

    Lexicon(const fs::path& directory, const fs::path& bundled, const char* name, const char* bundledName)
    {
        const auto custom = directory / name;
        const auto base = !directory.empty() && hasFiles(custom) ? custom : bundled / "spelling" / bundledName;
        if (!hasFiles(base)) return;
        engine = std::make_unique<Hunspell>(hunspellPath(base, ".aff").c_str(), hunspellPath(base, ".dic").c_str());
        const auto& encoding = engine->get_dict_encoding();
        latin1 = encoding == "ISO8859-1" || encoding == "ISO-8859-1";
        if (!latin1 && encoding != "UTF-8") engine.reset();
    }

    std::optional<std::string> encode(std::string_view word) const
    {
        if (!engine) return {};
        return latin1 ? toLatin1(word) : std::optional{std::string(word)};
    }
};

} // namespace

struct SpellingDictionary::Dictionaries {
    Lexicon german;
    Lexicon english;
    std::array<std::unordered_map<std::string, bool>, 3> spellingCache;

    Dictionaries(const fs::path& directory, const fs::path& bundled)
        : german(directory, bundled, "de_DE", "de_DE_frami"), english(directory, bundled, "en_US", "en_US") {}

    std::array<const Lexicon*, 2> selected(Language language) const
    {
        return {language == Language::english ? nullptr : &german,
                language == Language::german ? nullptr : &english};
    }
};

SpellingDictionary::SpellingDictionary(const fs::path& directory, const fs::path& bundled)
    : dictionaries(std::make_unique<Dictionaries>(directory, bundled)) {}

SpellingDictionary::~SpellingDictionary() = default;

bool SpellingDictionary::hasDictionary(const fs::path& directory)
{
    return hasFiles(directory / "de_DE") || hasFiles(directory / "en_US");
}

bool SpellingDictionary::available(Language language) const
{
    const auto selected = dictionaries->selected(language);
    return std::any_of(selected.begin(), selected.end(), [](const auto* lexicon) {
        return lexicon && lexicon->engine;
    });
}

bool SpellingDictionary::correct(std::string_view word, Language language)
{
    auto& cache = dictionaries->spellingCache[static_cast<std::size_t>(language)];
    if (cache.size() >= 8192) cache.clear();
    const auto [entry, inserted] = cache.try_emplace(std::string(word), false);
    if (inserted) {
        for (const auto* lexicon : dictionaries->selected(language)) {
            if (!lexicon) continue;
            const auto term = lexicon->encode(word);
            if (term && lexicon->engine->spell(*term)) {
                entry->second = true;
                break;
            }
        }
    }
    return entry->second;
}

std::vector<std::string> SpellingDictionary::suggestions(std::string_view word, Language language)
{
    const auto selected = dictionaries->selected(language);
    std::array<std::vector<std::string>, 2> ranked;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        const auto* lexicon = selected[i];
        if (!lexicon) continue;
        const auto term = lexicon->encode(word);
        if (!term) continue;
        ranked[i] = lexicon->engine->suggest(*term);
        if (lexicon->latin1) {
            for (auto& suggestion : ranked[i]) suggestion = fromLatin1(suggestion);
        }
    }

    std::vector<std::string> result;
    for (std::size_t rank = 0; rank < std::max(ranked[0].size(), ranked[1].size()); ++rank) {
        for (auto& list : ranked) {
            if (rank < list.size() && std::find(result.begin(), result.end(), list[rank]) == result.end()) {
                result.push_back(std::move(list[rank]));
                if (result.size() == 16) return result;
            }
        }
    }
    return result;
}
