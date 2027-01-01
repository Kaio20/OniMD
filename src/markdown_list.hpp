#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct Document;

constexpr int markdownIndent = 4;

struct ListNumberingRule {
    int step = 0;
    bool restart = false;
};

struct ListItem {
    int indent = 0;
    std::size_t marker = 0;
    std::size_t markerEnd = 0;
    std::size_t body = 0;
    std::optional<std::size_t> checkbox;
    std::size_t checkboxEnd = 0;
    bool checked = false;
    char delimiter = '-';
    int number = -1;
    int ordinal = 1;
    ListNumberingRule numbering;
    std::size_t depth = 0;

    bool ordered() const { return number >= 0; }
};

class ListNumbering {
public:
    void add(ListItem& item, std::optional<ListNumberingRule> rule = std::nullopt);
    void reset() { levels.clear(); }

private:
    struct Level {
        int indent;
        char delimiter;
        int ordinal;
        int step = 1;
    };
    std::vector<Level> levels;
};

std::optional<ListItem> parseListItem(std::string_view line);
std::string liveListMarker(const ListItem& item);
bool continueList(Document& document);
bool indentList(Document& document, bool outdent);
bool toggleTask(Document& document, std::size_t row);
