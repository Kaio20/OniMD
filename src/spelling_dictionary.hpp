#pragma once

#include "writing_dictionary.hpp"

#include <memory>

class SpellingDictionary {
public:
    using Language = WritingDictionary::Language;

    SpellingDictionary(const std::filesystem::path& directory, const std::filesystem::path& bundled);
    ~SpellingDictionary();

    static bool hasDictionary(const std::filesystem::path& directory);
    bool available(Language language) const;
    bool correct(std::string_view word, Language language);
    std::vector<std::string> suggestions(std::string_view word, Language language);

private:
    struct Dictionaries;
    std::unique_ptr<Dictionaries> dictionaries;
};
