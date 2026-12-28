#include "writing_dictionary.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <tuple>

namespace {
constexpr std::string_view upperGerman = u8"ÄÖÜẞ";
constexpr std::string_view lowerGerman = u8"äöüß";
constexpr std::size_t germanOffsets[] = {0, 2, 4, 6, 9};

std::string changeCase(std::string_view text, bool upper, bool firstOnly = false)
{
    std::string result;
    for (std::size_t i = 0; i < text.size();) {
        const auto start = i++;
        while (i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) ++i;
        const auto letter = text.substr(start, i - start);
        const char c = letter.front();
        if (upper && c >= 'a' && c <= 'z') result += static_cast<char>(c - 'a' + 'A');
        else if (!upper && c >= 'A' && c <= 'Z') result += static_cast<char>(c - 'A' + 'a');
        else {
            const auto german = (upper ? lowerGerman : upperGerman).find(letter);
            if (german == std::string_view::npos || letter.size() < 2) result += letter;
            else if (!upper) result += lowerGerman.substr(german / 2 * 2, 2);
            else result += upperGerman.substr(german, germanOffsets[german / 2 + 1] - german);
        }
        if (firstOnly) {
            result += text.substr(i);
            break;
        }
    }
    return result;
}

bool startsUpper(std::string_view text)
{
    return !text.empty() && changeCase(text, false, true) != text;
}

bool isSingleWord(std::string_view word)
{
    return !word.empty() &&
           ((word.front() >= 'a' && word.front() <= 'z') || static_cast<unsigned char>(word.front()) >= 0xC0) &&
           word.find_first_of(" \t./,()[]:") == std::string_view::npos;
}
} // namespace

std::string WritingDictionary::fold(std::string_view text)
{
    return changeCase(text, false);
}

std::string WritingDictionary::matchCase(std::string word, std::string_view original)
{
    if (!startsUpper(original)) return word;
    if (changeCase(original, false, true) != fold(original) && original == changeCase(original, true)) {
        return changeCase(word, true);
    }
    return changeCase(word, true, true);
}

WritingDictionary::Lexicon::Lexicon(const std::filesystem::path& path)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return;
    std::ifstream input(path);
    std::string line;
    bool firstLine = true;
    while (std::getline(input, line)) {
        if (firstLine && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
        firstLine = false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        if (line.front() == '@') {
            const auto separator = line.find('\t');
            if (separator == std::string::npos) continue;
            const auto found = entries.find(std::string_view(line).substr(1, separator - 1));
            if (found != entries.end()) {
                const auto count = line.substr(separator + 1);
                if (!count.empty() && count.size() <= 5 && count.find_first_not_of("0123456789") == std::string::npos) {
                    found->second.frequency += std::stoi(count);
                }
            }
            continue;
        }
        std::vector<std::string> group;
        std::size_t begin = 0;
        while (begin < line.size()) {
            const auto end = line.find('\t', begin);
            const auto term = std::string_view(line).substr(begin, end - begin);
            if (!term.empty()) {
                auto& entry = entries[fold(term)];
                if (entry.spelling.empty()) entry.spelling = term;
                if (entry.groups.empty() || entry.groups.back() != groups.size()) entry.groups.push_back(groups.size());
                group.emplace_back(term);
            }
            if (end == std::string::npos) break;
            begin = end + 1;
        }
        if (!group.empty()) groups.push_back(std::move(group));
    }
}

WritingDictionary::WritingDictionary(const std::filesystem::path& directory)
    : english(directory / "en.tsv"), german(directory / "de.tsv")
{
}

std::array<const WritingDictionary::Lexicon*, 2> WritingDictionary::lexicons(Language language) const
{
    return {language == Language::german ? nullptr : &english, language == Language::english ? nullptr : &german};
}

bool WritingDictionary::available(Language language) const
{
    for (const auto* lexicon : lexicons(language)) {
        if (lexicon && !lexicon->entries.empty()) return true;
    }
    return false;
}

bool WritingDictionary::contains(std::string_view word, Language language) const
{
    const auto key = fold(word);
    for (const auto* lexicon : lexicons(language)) {
        if (lexicon && lexicon->entries.find(key) != lexicon->entries.end()) return true;
    }
    return false;
}

std::string WritingDictionary::complete(std::string_view prefix, Language language) const
{
    const auto key = fold(prefix);
    if (key.size() < 2 || key.size() > 80 || !isSingleWord(key)) return {};
    const bool capitalized = startsUpper(prefix);
    std::string best;
    std::tuple<bool, int, std::size_t, std::ptrdiff_t> bestRank{};
    for (const auto* lexicon : lexicons(language)) {
        if (!lexicon) continue;
        for (auto it = lexicon->entries.upper_bound(key);
             it != lexicon->entries.end() && it->first.compare(0, key.size(), key) == 0; ++it) {
            const auto& [word, entry] = *it;
            if (!isSingleWord(word)) continue;
            const auto rank = std::make_tuple(capitalized || !startsUpper(entry.spelling),
                                              entry.frequency, entry.groups.size(),
                                              -static_cast<std::ptrdiff_t>(word.size()));
            if (best.empty() || rank > bestRank) {
                best = entry.spelling;
                bestRank = rank;
            }
        }
    }
    return matchCase(std::move(best), prefix);
}

std::vector<std::string> WritingDictionary::synonyms(std::string_view word, Language language) const
{
    const auto key = fold(word);
    std::vector<std::string> result;
    std::set<std::string> seen{key};
    for (const auto* lexicon : lexicons(language)) {
        if (!lexicon) continue;
        const auto found = lexicon->entries.find(key);
        if (found == lexicon->entries.end()) continue;
        for (const auto index : found->second.groups) {
            for (const auto& term : lexicon->groups[index]) {
                if (term.size() <= 100 && seen.insert(fold(term)).second) {
                    result.push_back(matchCase(term, word));
                    if (result.size() == 32) return result;
                }
            }
        }
    }
    return result;
}

TranslationDictionary::Terms TranslationDictionary::read(const std::filesystem::path& directory,
                                                         const std::filesystem::path& bundled, const char* file)
{
    auto path = bundled / file;
    std::error_code error;
    if (!directory.empty() && std::filesystem::is_regular_file(directory / file, error)) path = directory / file;
    std::ifstream input(path);
    Terms terms;
    std::string line;
    bool firstLine = true;
    while (std::getline(input, line)) {
        if (firstLine && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
        firstLine = false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        const auto first = line.find('\t');
        if (first == std::string::npos || first == 0 || first > 100) continue;

        const std::string_view values(line);
        auto& translations = terms[WritingDictionary::fold(values.substr(0, first))];
        auto begin = first + 1;
        while (begin < line.size() && translations.size() < 32) {
            const auto end = line.find('\t', begin);
            const auto value = values.substr(begin, end - begin);
            if (!value.empty() && value.size() <= 100 &&
                std::find(translations.begin(), translations.end(), value) == translations.end()) {
                translations.emplace_back(value);
            }
            if (end == std::string::npos) break;
            begin = end + 1;
        }
    }
    return terms;
}

TranslationDictionary::TranslationDictionary(const std::filesystem::path& directory, const std::filesystem::path& bundled)
    : germanToEnglish(read(directory, bundled, "de-en.tsv")), englishToGerman(read(directory, bundled, "en-de.tsv"))
{
}

const std::vector<std::string>& TranslationDictionary::lookup(std::string_view word,
                                                             WritingDictionary::Language source) const
{
    static const std::vector<std::string> empty;
    const auto& terms = source == WritingDictionary::Language::german ? germanToEnglish : englishToGerman;
    const auto found = terms.find(WritingDictionary::fold(word));
    return found == terms.end() ? empty : found->second;
}

bool TranslationDictionary::available(WritingDictionary::Language source) const
{
    return (source != WritingDictionary::Language::english && !germanToEnglish.empty()) ||
           (source != WritingDictionary::Language::german && !englishToGerman.empty());
}
