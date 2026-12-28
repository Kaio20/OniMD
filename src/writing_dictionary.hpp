#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

class WritingDictionary {
public:
    enum class Language { german, english, all };

    explicit WritingDictionary(const std::filesystem::path& directory);
    std::string complete(std::string_view prefix, Language language) const;
    std::vector<std::string> synonyms(std::string_view word, Language language) const;
    bool available(Language language) const;
    bool contains(std::string_view word, Language language) const;

    static std::string fold(std::string_view text);
    static std::string matchCase(std::string word, std::string_view original);

private:
    struct Entry {
        std::string spelling;
        std::vector<std::size_t> groups;
        int frequency = 0;
    };

    struct Lexicon {
        std::map<std::string, Entry, std::less<>> entries;
        std::vector<std::vector<std::string>> groups;
        explicit Lexicon(const std::filesystem::path& path);
    };

    Lexicon english;
    Lexicon german;
    std::array<const Lexicon*, 2> lexicons(Language language) const;
};

class TranslationDictionary {
public:
    TranslationDictionary(const std::filesystem::path& directory, const std::filesystem::path& bundled);
    const std::vector<std::string>& lookup(std::string_view word, WritingDictionary::Language source) const;
    bool available(WritingDictionary::Language source) const;

private:
    using Terms = std::map<std::string, std::vector<std::string>, std::less<>>;
    static Terms read(const std::filesystem::path& directory, const std::filesystem::path& bundled, const char* file);
    Terms germanToEnglish;
    Terms englishToGerman;
};
