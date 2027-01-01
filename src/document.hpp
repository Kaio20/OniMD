#pragma once

#include "markdown_list.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct Document {
    using Position = std::size_t;
    enum class EditGroup { separate, typing, backspace, deleteForward, markdownWrap };
    struct Statistics {
        Position characters = 0;
        Position words = 0;
    };
    struct MarkdownPair {
        Position open;
        Position close;
        char marker;
    };
    static constexpr Position markdownMarkerLength = 2;

    struct Change {
        Position at;
        std::string removed;
        std::string inserted;
        Position cursorBefore;
        Position anchorBefore;
        Position cursorAfter;
        Position anchorAfter;
        std::vector<MarkdownPair> pairsBefore;
        std::vector<MarkdownPair> pairsAfter;
    };

    std::string text;
    std::vector<Position> lines{0};
    std::vector<bool> codeLines{false};
    std::vector<bool> fenceLines{false};
    std::vector<std::vector<std::pair<Position, Position>>> commentRanges{1};
    std::vector<std::optional<ListItem>> listItems{std::nullopt};
    std::filesystem::path path;
    Position cursor = 0;
    Position anchor = 0;
    std::vector<Change> undoHistory;
    std::vector<Change> redoHistory;
    std::vector<MarkdownPair> markdownPairs;

    struct LineChange {
        Position revision = 0;
        Position first = 0;
        Position oldEnd = 0;
        Position newEnd = 0;
    };
    const LineChange& lineChange() const { return lastLineChange; }

    Position selectionStart() const { return std::min(cursor, anchor); }
    Position selectionEnd() const { return std::max(cursor, anchor); }
    bool hasSelection() const { return cursor != anchor; }
    std::string_view selected() const;
    Statistics statistics() const;
    std::string_view line(Position row) const;
    Position rowAt(Position offset) const;
    Position previous(Position offset) const;
    Position next(Position offset) const;
    Position previousWord(Position offset) const;
    Position nextWord(Position offset) const;
    std::pair<Position, Position> wordAt(Position offset) const;
    std::pair<Position, Position> writingWordAt(Position offset) const;
    void move(Position offset, bool extend = false);
    void replace(std::string_view value, EditGroup group = EditGroup::separate);
    void replaceAt(Position begin, Position end, std::string_view value,
                   Position offsetAfter, bool keepSelection = false,
                   EditGroup group = EditGroup::separate);
    void erase(Position begin, Position end, EditGroup group = EditGroup::separate);
    void insertMarkdownPair(Position at, char marker, Position typed);
    bool wrapSelectionWithMarkdown(std::string_view input);
    std::optional<std::pair<Position, Position>> markdownPairDeletion(Position caret, bool backwards) const;
    void finishEditGroup();
    void undo();
    void redo();
    void reset(std::string value = {}, std::filesystem::path file = {});

private:
    mutable std::optional<Statistics> cachedStatistics;
    EditGroup lastGroup = EditGroup::separate;
    Position markdownWrapTyped = 0;
    char markdownWrapMarker = '\0';
    std::chrono::steady_clock::time_point lastGroupedEdit{};
    LineChange lastLineChange;
    struct MarkdownState {
        Position fenceLength = 0;
        char fence = '\0';
        bool inComment = false;
        bool inList = false;
    };
    std::vector<MarkdownState> markdownStates{1};
    void indexLines();
    void applyEdit(Position begin, Position removed, const std::string& inserted);
    Position indexMarkdown(Position first, Position changedEnd);
    void replaceRange(Position begin, Position end, std::string_view value,
                      std::optional<Position> offsetAfter = {}, bool keepSelection = false,
                      EditGroup group = EditGroup::separate, std::optional<MarkdownPair> newPair = {});
};

bool isHorizontalRule(std::string_view line);
std::string normalizeText(std::string_view input);
bool readMarkdown(const std::filesystem::path& file, std::string& contents);
bool writeFileAtomically(const std::filesystem::path& file, const std::string& contents);

class MarkdownBackups {
public:
    MarkdownBackups();
    bool save(const std::filesystem::path& file, const std::string& contents);
    void renamed(const std::filesystem::path& from, const std::filesystem::path& to);
    void discardAfterCleanExit() const;

private:
    struct Backup {
        std::filesystem::path document;
        std::filesystem::path file;
        bool saved = false;
    };

    std::string suffix;
    std::vector<Backup> backups;
};
