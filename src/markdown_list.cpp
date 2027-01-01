#include "markdown_list.hpp"

#include "document.hpp"

namespace {

constexpr int maxNumber = 999999999;

bool space(char c)
{
    return c == ' ' || c == '\t';
}

bool digit(char c)
{
    return c >= '0' && c <= '9';
}

bool blank(std::string_view line)
{
    return std::all_of(line.begin(), line.end(), space);
}

std::string sourceMarker(const ListItem& item, int number)
{
    return item.ordered() ? std::to_string(number) + item.delimiter
                          : std::string(1, item.delimiter);
}

std::string alphabetic(int number)
{
    std::string result;
    for (number = std::max(1, number); number > 0; number = (number - 1) / 26) {
        result.push_back(static_cast<char>('a' + (number - 1) % 26));
    }
    std::reverse(result.begin(), result.end());
    return result;
}

class ListBlock {
public:
    ListBlock(Document& document, std::size_t row, std::size_t column)
        : document(document), start(row), end(row + 1), column(column)
    {
        const auto inBlock = [&](std::size_t index) {
            return document.listItems[index] || blank(document.line(index));
        };
        while (start > 0 && inBlock(start - 1)) --start;
        while (end < document.lines.size() && inBlock(end)) ++end;
        while (start < row && !document.listItems[start]) ++start;
        while (end > row + 1 && !document.listItems[end - 1]) --end;
        active = row - start;
        for (auto index = start; index < end; ++index) {
            const auto& item = document.listItems[index];
            lines.push_back({std::string(document.line(index)), item ? item->numbering : ListNumberingRule{}});
        }
    }

    std::string& line() { return lines[active].text; }

    int stepAfter(const ListItem& item) const
    {
        for (auto index = start + active + 1; index < end; ++index) {
            const auto& following = document.listItems[index];
            if (!following || following->indent > item.indent) continue;
            if (following->indent == item.indent && following->delimiter == item.delimiter &&
                !following->numbering.restart) return following->numbering.step;
            break;
        }
        return item.numbering.step;
    }

    void split(std::size_t selectionEnd, std::string prefix, int step)
    {
        std::string following = prefix + line().substr(selectionEnd);
        line().erase(column);
        ++active;
        lines.insert(lines.begin() + active, {std::move(following), {step, false}});
        column = prefix.size();
    }

    void changeIndent(const ListItem& item, int indentation)
    {
        const int difference = indentation - item.indent;
        for (auto index = active; index < lines.size(); ++index) {
            auto& text = lines[index].text;
            const auto part = parseListItem(text);
            if (index != active && !part && blank(text)) continue;
            if (!part || (index != active && part->indent <= item.indent)) break;
            const auto spaces = static_cast<std::size_t>(part->indent + difference);
            text.replace(0, part->marker, spaces, ' ');
            if (index == active) {
                column = column < part->marker ? spaces : column - part->marker + spaces;
            }
        }
        if (item.ordered() && !item.numbering.restart) {
            const auto part = parseListItem(line());
            replaceNumber(*part, 1, active);
            lines[active].numbering.step = 0;
        }
    }

    void endItem()
    {
        line().clear();
        column = 0;
    }

    void commit()
    {
        ListNumbering numbers;
        std::string replacement;
        std::size_t cursor = 0;
        for (std::size_t index = 0; index < lines.size(); ++index) {
            const auto& line = lines[index];
            if (auto item = parseListItem(line.text)) {
                // Structural edits preserve the direction and written restarts.
                numbers.add(*item, line.numbering);
                if (item->ordered()) replaceNumber(*item, item->ordinal, index);
            }
            if (index) replacement += '\n';
            if (index == active) cursor = replacement.size() + column;
            replacement += line.text;
        }
        const auto begin = document.lines[start];
        const auto finish = document.lines[end - 1] + document.line(end - 1).size();
        document.replaceAt(begin, finish, replacement, cursor);
    }

private:
    Document& document;
    std::size_t start, end, column;
    std::size_t active = 0;
    struct Line {
        std::string text;
        ListNumberingRule numbering;
    };
    std::vector<Line> lines;

    void replaceNumber(const ListItem& item, int number, std::size_t index)
    {
        if (item.number == number) return;
        const auto value = std::to_string(number);
        const auto oldEnd = item.markerEnd - 1;
        if (index == active && column > item.marker) {
            column = item.marker + value.size() + (column > oldEnd ? column - oldEnd : 0);
        }
        lines[index].text.replace(item.marker, oldEnd - item.marker, value);
    }
};

std::optional<std::size_t> previousAtOrAbove(const Document& document, std::size_t row, const ListItem& item,
                                         bool sameLevel)
{
    while (row > 0) {
        --row;
        if (const auto& previous = document.listItems[row]) {
            if (previous->indent < item.indent) return sameLevel ? std::nullopt : std::optional(row);
            if (sameLevel && previous->indent == item.indent) return row;
        } else if (!blank(document.line(row))) {
            break;
        }
    }
    return {};
}

} // namespace

std::optional<ListItem> parseListItem(std::string_view line)
{
    ListItem item;
    while (item.marker < line.size() && space(line[item.marker])) {
        item.indent += line[item.marker] == '\t' ? markdownIndent - item.indent % markdownIndent : 1;
        ++item.marker;
    }
    if (item.marker == line.size()) return {};

    auto end = item.marker;
    const auto first = line[end];
    if (first == '-' || first == '+' || first == '*') {
        item.delimiter = first;
        ++end;
    } else {
        item.number = 0;
        while (end < line.size() && digit(line[end])) {
            if (end - item.marker == 9) return {};
            item.number = 10 * item.number + (line[end++] - '0');
        }
        if (end == item.marker || end == line.size() || (line[end] != '.' && line[end] != ')')) return {};
        item.delimiter = line[end++];
    }
    if (end == line.size() || !space(line[end])) return {};
    item.markerEnd = end;
    while (end < line.size() && space(line[end])) ++end;

    if (end + 2 < line.size() && line[end] == '[' && line[end + 1] != '[' && line[end + 1] != ']') {
        auto closing = end + 2;
        while (closing < line.size() && (static_cast<unsigned char>(line[closing]) & 0xC0) == 0x80) ++closing;
        if (closing < line.size() && line[closing] == ']' &&
            (closing + 1 == line.size() || space(line[closing + 1]))) {
            item.checkbox = end + 1;
            item.checkboxEnd = closing;
            item.checked = line[end + 1] != ' ';
            end = closing + 1;
            while (end < line.size() && space(line[end])) ++end;
        }
    }
    item.body = end;
    return item;
}

void ListNumbering::add(ListItem& item, std::optional<ListNumberingRule> rule)
{
    while (!levels.empty() && levels.back().indent > item.indent) levels.pop_back();
    const bool sameLevel = !levels.empty() && levels.back().indent == item.indent;
    const bool sameList = sameLevel && levels.back().delimiter == item.delimiter;
    if (!sameLevel) {
        levels.push_back({item.indent, item.delimiter, item.number});
    } else if (!sameList) {
        levels.back() = {item.indent, item.delimiter, item.number};
    }

    item.depth = levels.size() - 1;
    if (item.ordered()) {
        auto& level = levels.back();
        if (rule) {
            item.numbering = *rule;
        } else if (sameList) {
            const int difference = item.number - level.ordinal;
            if (difference == -1 || difference == 1) {
                item.numbering.step = difference;
            } else if (item.number != std::clamp(level.ordinal + level.step, 0, maxNumber)) {
                item.numbering = {1, true};
            }
        }
        if (item.numbering.step) level.step = item.numbering.step;
        if (sameList && !item.numbering.restart) {
            level.ordinal = std::clamp(level.ordinal + level.step, 0, maxNumber);
        } else {
            level.ordinal = item.number;
        }
        item.ordinal = level.ordinal;
        item.numbering.step = level.step;
    }
}

std::string liveListMarker(const ListItem& item)
{
    if (!item.ordered()) return item.depth % 2 ? "◦" : "•";
    return (item.depth % 2 ? alphabetic(item.ordinal) : std::to_string(item.ordinal)) + ".";
}

bool continueList(Document& document)
{
    const auto begin = document.selectionStart();
    const auto end = document.selectionEnd();
    const auto row = document.rowAt(begin);
    const auto& item = document.listItems[row];
    const auto column = begin - document.lines[row];
    if (!item || document.rowAt(end) != row || column < item->body) return false;

    ListBlock block(document, row, column);
    const auto line = document.line(row);
    if (blank(line.substr(item->body))) {
        if (const auto parent = previousAtOrAbove(document, row, *item, false)) {
            block.changeIndent(*item, document.listItems[*parent]->indent);
        } else {
            block.endItem();
        }
    } else {
        const int step = block.stepAfter(*item);
        if (item->ordered() && item->ordinal == 0 && step < 0) return false;
        auto prefix = std::string(line.substr(0, item->marker));
        prefix += sourceMarker(*item, std::min(maxNumber, item->ordinal + step));
        prefix += item->checkbox ? " [ ] " : " ";
        block.split(end - document.lines[row], std::move(prefix), step);
    }
    block.commit();
    return true;
}

bool indentList(Document& document, bool outdent)
{
    const auto row = document.rowAt(document.cursor);
    const auto& item = document.listItems[row];
    if (!item) return false;
    const auto parent = previousAtOrAbove(document, row, *item, !outdent);
    if (!parent) return true;

    const auto& preceding = *document.listItems[*parent];
    int indentation = preceding.indent;
    if (!outdent) {
        indentation += std::max(markdownIndent, static_cast<int>(preceding.markerEnd - preceding.marker) + 1);
        for (auto index = *parent + 1; index < row; ++index) {
            const auto& sibling = document.listItems[index];
            if (sibling && sibling->depth == preceding.depth + 1) {
                indentation = sibling->indent;
                break;
            }
        }
    }
    ListBlock block(document, row, document.cursor - document.lines[row]);
    block.changeIndent(*item, indentation);
    block.commit();
    return true;
}

bool toggleTask(Document& document, std::size_t row)
{
    const auto& item = document.listItems[row];
    if (!item || !item->checkbox) return false;
    const auto offset = document.lines[row] + *item->checkbox;
    document.replaceAt(offset, document.lines[row] + item->checkboxEnd, item->checked ? " " : "x", 1, true);
    return true;
}
