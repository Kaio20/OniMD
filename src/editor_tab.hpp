#pragma once

#include "document.hpp"

#include <chrono>
#include <optional>

using SaveClock = std::chrono::steady_clock;

inline bool isMarkdownFile(const std::filesystem::path& path)
{
    auto extension = path.extension().u8string();
    for (auto& ch : extension) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return extension == ".md" || extension == ".markdown";
}

inline std::string displayFileName(const std::filesystem::path& path)
{
    return isMarkdownFile(path) ? path.stem().u8string() : path.filename().u8string();
}

enum class ReferenceDoc { welcome, shortcuts, credits };

struct EditorTab {
    Document document;
    std::optional<ReferenceDoc> referenceDoc;
    std::string lastSaved;
    std::string untitledName = "Untitled.md";
    std::optional<SaveClock::time_point> firstEdit;
    SaveClock::time_point lastEdit{};
    std::filesystem::path temporaryPath;
    bool recoveryWritten = false;
    bool recoveredDraft = false;
    SaveClock::time_point retryRecoveryAt{};
    bool autosave = false;
    bool saveFailed = false;
    bool caretAtWrapEnd = false;
    int scrollY = 0;
    std::optional<float> desiredColumn;

    std::string name() const
    {
        return document.path.empty() ? untitledName : document.path.filename().u8string();
    }

    bool dirty() const { return !referenceDoc && (recoveredDraft || document.text != lastSaved); }

    void edited(SaveClock::time_point now)
    {
        if (!dirty()) {
            firstEdit.reset();
            return;
        }
        if (!firstEdit) firstEdit = now;
        lastEdit = now;
    }

    std::optional<SaveClock::time_point> deadline(std::chrono::seconds interval) const
    {
        using namespace std::chrono_literals;
        if (!firstEdit || !dirty()) return {};
        const bool savingOriginal = autosave && !saveFailed;
        const bool waitingForFirstCopy = !savingOriginal && !recoveryWritten && !saveFailed &&
            retryRecoveryAt == SaveClock::time_point{};
        const auto due = waitingForFirstCopy ? *firstEdit + 5min
                       : interval > 0s ? *firstEdit + interval : std::min(lastEdit + 500ms, *firstEdit + 3s);
        return std::max(due, retryRecoveryAt);
    }

    void saved()
    {
        lastSaved = document.text;
        firstEdit.reset();
        retryRecoveryAt = {};
        recoveryWritten = false;
        recoveredDraft = false;
        autosave = true;
        saveFailed = false;
    }
};
