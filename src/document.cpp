#include "document.hpp"

#include <cctype>
#include <fstream>
#include <array>
#include <iterator>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

bool continuation(char ch)
{
    return (static_cast<unsigned char>(ch) & 0xC0) == 0x80;
}

int wordKind(char ch)
{
    const auto c = static_cast<unsigned char>(ch);
    if (std::isspace(c)) return 0;
    return std::isalnum(c) || c >= 128 || ch == '_' ? 1 : 2;
}

bool isWordCharacter(std::string_view character)
{
    const auto first = static_cast<unsigned char>(character.front());
    if (first < 128) return std::isalnum(first) != 0;
    if (character.size() < 2 || character.size() > 4 || continuation(character.front())) return false;

    const unsigned leadMask = character.size() == 2 ? 0x1F : character.size() == 3 ? 0x0F : 0x07;
    char32_t point = first & leadMask;
    for (const auto byte : character.substr(1)) {
        point = (point << 6) | (static_cast<unsigned char>(byte) & 0x3F);
    }
    // Treat typographic spaces, punctuation and standalone symbols as separators.
    return point >= 0xC0 && point != 0xD7 && point != 0xF7 &&
           !(point >= 0x2000 && point <= 0x2BFF) &&
           !(point >= 0x3000 && point <= 0x303F) &&
           !(point >= 0xFE00 && point <= 0xFE0F) && point != 0xFEFF &&
           !(point >= 0x1F000 && point <= 0x1FAFF);
}
bool replaceFile(const std::filesystem::path& source, const std::filesystem::path& target)
{
#ifdef _WIN32
    return MoveFileExW(source.c_str(), target.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::error_code error;
    std::filesystem::rename(source, target, error);
    return !error;
#endif
}

} // namespace

std::string normalizeText(std::string_view input)
{
    if (input.substr(0, 3) == "\xEF\xBB\xBF") {
        input.remove_prefix(3);
    }
    std::string result;
    result.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] != '\r') {
            result.push_back(input[i]);
            continue;
        }
        result.push_back('\n');
        if (i + 1 < input.size() && input[i + 1] == '\n') {
            ++i;
        }
    }
    return result;
}

std::string_view Document::selected() const
{
    return std::string_view(text).substr(selectionStart(), selectionEnd() - selectionStart());
}

namespace {

Document::Statistics countText(std::string_view text)
{
    Document::Statistics counts;
    bool inWord = false;
    const auto next = [&](std::size_t offset) {
        while (++offset < text.size() && continuation(text[offset])) {}
        return offset;
    };
    for (std::size_t offset = 0; offset < text.size();) {
        const auto end = next(offset);
        const auto character = text.substr(offset, end - offset);
        const bool word = isWordCharacter(character);
        const bool connector = character == "'" || character == "’" || character == "-" || character == "_";
        ++counts.characters;
        if (word && !inWord) ++counts.words;
        inWord = word || (connector && inWord && end < text.size() &&
                          isWordCharacter(text.substr(end, next(end) - end)));
        offset = end;
    }
    return counts;
}

} // namespace

Document::Statistics Document::statistics() const
{
    if (!cachedStatistics) cachedStatistics = countText(text);
    return *cachedStatistics;
}

std::string_view Document::line(Position row) const
{
    const auto end = row + 1 < lines.size() ? lines[row + 1] - 1 : text.size();
    return std::string_view(text).substr(lines[row], end - lines[row]);
}

Document::Position Document::rowAt(Position offset) const
{
    return static_cast<Position>(std::upper_bound(lines.begin(), lines.end(), offset) - lines.begin() - 1);
}

Document::Position Document::previous(Position offset) const
{
    if (offset > 0) {
        while (--offset > 0 && continuation(text[offset])) {}
    }
    return offset;
}

Document::Position Document::next(Position offset) const
{
    if (offset < text.size()) {
        while (++offset < text.size() && continuation(text[offset])) {}
    }
    return offset;
}

Document::Position Document::previousWord(Position offset) const
{
    while (offset > 0 && wordKind(text[previous(offset)]) == 0) {
        offset = previous(offset);
    }
    if (offset > 0) {
        offset = previous(offset);
        const auto kind = wordKind(text[offset]);
        while (offset > 0 && wordKind(text[previous(offset)]) == kind) {
            offset = previous(offset);
        }
    }
    return offset;
}

Document::Position Document::nextWord(Position offset) const
{
    if (offset < text.size() && wordKind(text[offset]) != 0) {
        const auto kind = wordKind(text[offset]);
        while (offset < text.size() && wordKind(text[offset]) == kind) {
            offset = next(offset);
        }
    }
    while (offset < text.size() && wordKind(text[offset]) == 0) {
        offset = next(offset);
    }
    return offset;
}

std::pair<Document::Position, Document::Position> Document::wordAt(Position offset) const
{
    const auto row = rowAt(offset);
    const auto start = lines[row];
    const auto end = start + line(row).size();
    if (start == end) return {start, end};
    auto left = offset == end ? previous(end) : offset;
    auto right = next(left);
    const auto kind = wordKind(text[left]);
    while (left > start && wordKind(text[previous(left)]) == kind) {
        left = previous(left);
    }
    while (right < end && wordKind(text[right]) == kind) {
        right = next(right);
    }
    return {left, right};
}
std::pair<Document::Position, Document::Position> Document::writingWordAt(Position offset) const
{
    const std::string_view contents(text);
    auto character = [&](Position at) { return contents.substr(at, next(at) - at); };
    auto isPart = [&](Position at) {
        if (at == text.size()) return false;
        const auto value = character(at);
        if (isWordCharacter(value)) return true;
        return (value == "-" || value == "'" || value == u8"’") && at > 0 && next(at) < text.size() &&
               isWordCharacter(character(previous(at))) && isWordCharacter(character(next(at)));
    };

    auto begin = offset;
    auto end = offset;
    while (begin > 0 && isPart(previous(begin))) begin = previous(begin);
    while (isPart(end)) end = next(end);
    return {begin, end};
}

void Document::move(Position offset, bool extend)
{
    finishEditGroup();
    cursor = std::min(offset, text.size());
    if (!extend) {
        anchor = cursor;
    }
}

bool isHorizontalRule(std::string_view line)
{
    if (line.empty() || (line.front() != '-' && line.front() != '*' && line.front() != '_')) return false;
    const char marker = line.front();
    int count = 0;
    for (const char c : line) {
        if (c == marker) ++count;
        else if (c != ' ' && c != '\t') return false;
    }
    return count >= 3;
}

void Document::indexLines()
{
    cachedStatistics.reset();
    const auto oldSize = lines.size();
    lines.assign(1, 0);
    for (auto newline = text.find('\n'); newline != std::string::npos;
         newline = text.find('\n', newline + 1)) {
        lines.push_back(newline + 1);
    }

    codeLines.assign(lines.size(), false);
    fenceLines.assign(lines.size(), false);
    commentRanges.clear();
    commentRanges.resize(lines.size());
    listItems.assign(lines.size(), std::nullopt);
    markdownStates.assign(lines.size(), {});
    indexMarkdown(0, lines.size());
    lastLineChange = {lastLineChange.revision + 1, 0, oldSize, lines.size()};
}

void Document::applyEdit(Position begin, Position removed, const std::string& inserted)
{
    const auto first = rowAt(begin);
    const auto oldEnd = rowAt(begin + removed) + 1;
    const auto oldSize = lines.size();
    const auto startByte = lines[first];
    const auto oldEndByte = oldEnd == oldSize ? text.size() : lines[oldEnd];
    // Match the full scan even for malformed UTF-8 crossing a line boundary.
    const auto isCountBoundary = [&](Position byte) {
        return byte == 0 || byte == text.size() || !continuation(text[byte]);
    };
    Statistics before;
    if (cachedStatistics && isCountBoundary(startByte) && isCountBoundary(oldEndByte)) {
        before = countText(std::string_view(text).substr(startByte, oldEndByte - startByte));
    } else {
        cachedStatistics.reset();
    }
    text.replace(begin, removed, inserted);

    std::vector<Position> added;
    for (auto newline = inserted.find('\n'); newline != std::string::npos;
         newline = inserted.find('\n', newline + 1)) {
        added.push_back(begin + newline + 1);
    }
    const auto newEnd = first + 1 + added.size();
    if (newEnd != oldEnd) {
        const auto splice = [&](auto& entries, const auto& empty) {
            entries.erase(entries.begin() + first, entries.begin() + oldEnd);
            entries.insert(entries.begin() + first, newEnd - first, empty);
        };
        splice(codeLines, false);
        splice(fenceLines, false);
        splice(commentRanges, decltype(commentRanges)::value_type{});
        splice(listItems, std::nullopt);
        splice(markdownStates, MarkdownState{});
        lines.erase(lines.begin() + first + 1, lines.begin() + oldEnd);
        lines.insert(lines.begin() + first + 1, added.begin(), added.end());
    } else {
        std::copy(added.begin(), added.end(), lines.begin() + first + 1);
    }
    if (removed != inserted.size()) {
        for (auto row = newEnd; row < lines.size(); ++row) {
            lines[row] = lines[row] - removed + inserted.size();
        }
    }

    if (cachedStatistics) {
        const auto endByte = newEnd == lines.size() ? text.size() : lines[newEnd];
        if (isCountBoundary(startByte) && isCountBoundary(endByte)) {
            const auto after = countText(std::string_view(text).substr(startByte, endByte - startByte));
            cachedStatistics->characters = cachedStatistics->characters - before.characters + after.characters;
            cachedStatistics->words = cachedStatistics->words - before.words + after.words;
        } else {
            cachedStatistics.reset();
        }
    }

    auto restart = first;
    while (restart > 0 && markdownStates[restart - 1].inList) --restart;
    const auto parsedEnd = indexMarkdown(restart, newEnd);
    lastLineChange = {lastLineChange.revision + 1, restart,
                      oldSize - (lines.size() - parsedEnd), parsedEnd};
}

Document::Position Document::indexMarkdown(Position first, Position changedEnd)
{
    ListNumbering numbers;
    auto [fenceLength, fence, inComment, inList] = first ? markdownStates[first - 1] : MarkdownState{};
    for (Position row = first; row < lines.size(); ++row) {
        const auto previous = markdownStates[row];
        auto& comments = commentRanges[row];
        comments.clear();
        const auto value = line(row);
        const auto first = value.find_first_not_of(' ');
        const char sign = first <= 3 ? value[first] : '\0';
        const auto after = sign == '`' || sign == '~' ? value.find_first_not_of(sign, first) : first;
        const auto length = first <= 3 ? std::min(after, value.size()) - first : 0;
        const bool pendingStrike = sign == '~' && length == 2 * markdownMarkerLength &&
            std::any_of(markdownPairs.begin(), markdownPairs.end(), [&](const MarkdownPair& pair) {
                return pair.marker == sign && pair.open == lines[row] + first &&
                       pair.close == pair.open + markdownMarkerLength;
            });
        const bool opens = !inComment && !fence && length >= 3 && !pendingStrike;
        const bool closes = fence && sign == fence && length >= fenceLength &&
            (after == std::string_view::npos || value.find_first_not_of(" \t", after) == std::string_view::npos);
        const bool code = fence || opens;
        codeLines[row] = code;
        fenceLines[row] = opens || closes;
        if (opens) { fence = sign; fenceLength = length; }
        if (closes) { fence = '\0'; fenceLength = 0; }

        if (!code && (inComment || value.find('%') != std::string_view::npos)) {
            for (Position i = 0; i < value.size();) {
                if (inComment || value.substr(i, 2) == "%%") {
                    const auto end = value.find("%%", i + (inComment ? 0 : 2));
                    const bool multiline = inComment || i == 0;
                    inComment = end == std::string_view::npos && multiline;
                    if (end == std::string_view::npos && !inComment) break;
                    const auto stop = inComment ? value.size() : end + 2;
                    comments.emplace_back(i, stop);
                    i = stop;
                } else if (value[i] == '\\') {
                    i += 2;
                } else if (value[i] == '`') {
                    const auto next = value.find_first_not_of('`', i);
                    const auto body = std::min(next, value.size());
                    const auto run = value.substr(i, body - i);
                    auto end = value.find(run, body);
                    while (end != std::string_view::npos &&
                           ((end && value[end - 1] == '`') ||
                            (end + run.size() < value.size() && value[end + run.size()] == '`'))) {
                        end = value.find(run, end + run.size());
                    }
                    i = end == std::string_view::npos ? body : end + run.size();
                } else {
                    ++i;
                }
            }
        }
        auto item = code || isHorizontalRule(value) ||
            (!comments.empty() && comments.front().first == 0)
            ? std::nullopt : parseListItem(value);
        if (item) {
            numbers.add(*item);
            inList = true;
        } else if (value.find_first_not_of(" \t") != std::string_view::npos) {
            numbers.reset();
            inList = false;
        }
        listItems[row] = item;
        markdownStates[row] = {fenceLength, fence, inComment, inList};
        if (row >= changedEnd && !inList && !previous.inList &&
            fence == previous.fence && fenceLength == previous.fenceLength &&
            inComment == previous.inComment) return row + 1;
    }
    return lines.size();
}

void Document::replace(std::string_view value, EditGroup group)
{
    replaceRange(selectionStart(), selectionEnd(), value, {}, false, group);
}

void Document::replaceAt(Position begin, Position end, std::string_view value, Position offsetAfter,
                         bool keepSelection, EditGroup group)
{
    replaceRange(begin, end, value, offsetAfter, keepSelection, group);
}

void Document::erase(Position begin, Position end, EditGroup group)
{
    replaceRange(begin, end, {}, {}, false, group);
}

void Document::insertMarkdownPair(Position at, char marker, Position typed)
{
    const auto close = at + typed;
    replaceRange(at, at, std::string(typed + markdownMarkerLength, marker), typed, false, EditGroup::typing,
                 MarkdownPair{close - markdownMarkerLength, close, marker});
}

bool Document::wrapSelectionWithMarkdown(std::string_view input)
{
    if (input.empty() || input.find_first_not_of(input.front()) != std::string_view::npos) return false;
    const auto marker = input.front();
    Position minimum = 1;
    Position maximum;
    switch (marker) {
        case '*':
        case '_': maximum = 3; break;
        case '`':
        case '[': maximum = 2; break;
        case '=':
        case '~':
        case '%': minimum = maximum = 2; break;
        default: return false;
    }
    if (input.size() > maximum) return false;

    auto begin = selectionStart();
    auto end = selectionEnd();
    auto body = selected();
    auto typed = input.size();
    if (!hasSelection()) {
        if (lastGroup != EditGroup::markdownWrap || undoHistory.empty() || marker != markdownWrapMarker ||
            std::chrono::steady_clock::now() - lastGroupedEdit > std::chrono::milliseconds(750)) return false;
        const auto& previous = undoHistory.back();
        if (cursor != previous.cursorAfter || anchor != previous.anchorAfter ||
            markdownWrapTyped + typed > maximum) return false;
        typed += markdownWrapTyped;
        begin = previous.at;
        end = begin + previous.inserted.size();
        body = previous.removed;
    }

    // The first '=' already creates '=='. Consume the second key without editing again.
    const auto width = std::max(minimum, typed);
    const char closer = marker == '[' ? ']' : marker;
    std::string replacement;
    if (marker == '[' || marker == '%') {
        replacement.assign(width, marker);
        replacement += body;
        replacement.append(width, closer);
    } else {
        for (Position start = 0; start < body.size();) {
            const auto newline = body.find('\n', start);
            const auto line = body.substr(start, newline == std::string_view::npos ? newline : newline - start);
            const auto first = line.find_first_not_of(" \t");
            if (first == std::string_view::npos) replacement += line;
            else {
                const auto last = line.find_last_not_of(" \t") + 1;
                replacement += line.substr(0, first);
                replacement.append(width, marker);
                replacement += line.substr(first, last - first);
                replacement.append(width, closer);
                replacement += line.substr(last);
            }
            if (newline == std::string_view::npos) break;
            replacement += '\n';
            start = newline + 1;
        }
    }
    const auto revision = lineChange().revision;
    replaceRange(begin, end, replacement, {}, false, EditGroup::markdownWrap);
    if (lastGroup == EditGroup::markdownWrap && (revision != lineChange().revision || !hasSelection())) {
        markdownWrapTyped = typed;
        markdownWrapMarker = marker;
    }
    return true;
}

void Document::replaceRange(Position begin, Position end, std::string_view value,
                            std::optional<Position> offsetAfter, bool keepSelection,
                            EditGroup group, std::optional<MarkdownPair> newPair)
{
    auto inserted = normalizeText(value);
    const auto removed = std::string_view(text).substr(begin, end - begin);
    if (inserted == removed) {
        return;
    }
    const auto position = begin + std::min(inserted.size(), offsetAfter.value_or(inserted.size()));
    const auto preserved = [&](Position original) {
        if (!keepSelection) return position;
        if (original <= begin) return original;
        if (original < end) return begin + inserted.size();
        return begin + inserted.size() + original - end;
    };
    const auto nextCursor = preserved(cursor);
    const auto nextAnchor = preserved(anchor);
    Change change{begin, std::string(removed), std::move(inserted), cursor, anchor, nextCursor, nextAnchor,
                  markdownPairs, {}};
    const auto adjustMarker = [&](Position& marker) {
        if (end <= marker) {
            marker = begin + change.inserted.size() + (marker - end);
            return true;
        }
        return begin >= marker + markdownMarkerLength;
    };
    markdownPairs.erase(std::remove_if(markdownPairs.begin(), markdownPairs.end(), [&](MarkdownPair& pair) {
        return !adjustMarker(pair.open) || !adjustMarker(pair.close);
    }), markdownPairs.end());
    if (newPair) markdownPairs.push_back(*newPair);
    change.pairsAfter = markdownPairs;
    applyEdit(change.at, change.removed.size(), change.inserted);
    cursor = change.cursorAfter;
    anchor = change.anchorAfter;
    const auto now = std::chrono::steady_clock::now();
    bool merged = false;
    if (group != EditGroup::separate && group == lastGroup && !undoHistory.empty() &&
        (group == EditGroup::markdownWrap || now - lastGroupedEdit <= std::chrono::milliseconds(750))) {
        auto& previous = undoHistory.back();
        if (previous.cursorAfter == change.cursorBefore && previous.anchorAfter == change.anchorBefore &&
            (group == EditGroup::markdownWrap ||
             previous.removed.size() + previous.inserted.size() + change.removed.size() + change.inserted.size() <= 4096)) {
            if (group == EditGroup::markdownWrap && previous.at == change.at && previous.inserted == change.removed) {
                previous.inserted = std::move(change.inserted);
                merged = true;
            } else if (group == EditGroup::typing && change.removed.empty() &&
                previous.at + previous.inserted.size() == change.at) {
                previous.inserted += change.inserted;
                merged = true;
            } else if (group == EditGroup::backspace && change.at + change.removed.size() == previous.at) {
                previous.at = change.at;
                previous.removed.insert(0, change.removed);
                merged = true;
            } else if (group == EditGroup::deleteForward && change.at == previous.at) {
                previous.removed += change.removed;
                merged = true;
            }
            if (merged) {
                previous.cursorAfter = change.cursorAfter;
                previous.anchorAfter = change.anchorAfter;
                previous.pairsAfter = std::move(change.pairsAfter);
            }
        }
    }
    if (!merged) {
        if (undoHistory.size() == 256) undoHistory.erase(undoHistory.begin());
        undoHistory.push_back(std::move(change));
    }
    lastGroup = group;
    lastGroupedEdit = now;
    redoHistory.clear();
}

std::optional<std::pair<Document::Position, Document::Position>> Document::markdownPairDeletion(
    Position caret, bool backwards) const
{
    for (const auto& pair : markdownPairs) {
        const auto end = pair.close + markdownMarkerLength;
        const bool empty = pair.open + markdownMarkerLength == pair.close;
        if (empty && caret == (backwards ? pair.close : pair.open)) return std::pair{pair.open, end};
        if (backwards ? caret > pair.close && caret <= end : caret >= pair.close && caret < end) {
            return std::pair{pair.close, end};
        }
    }
    return {};
}

void Document::finishEditGroup()
{
    lastGroup = EditGroup::separate;
}

void Document::undo()
{
    finishEditGroup();
    if (undoHistory.empty()) {
        return;
    }
    auto change = std::move(undoHistory.back());
    undoHistory.pop_back();
    markdownPairs = change.pairsBefore;
    applyEdit(change.at, change.inserted.size(), change.removed);
    cursor = change.cursorBefore;
    anchor = change.anchorBefore;
    redoHistory.push_back(std::move(change));
}

void Document::redo()
{
    finishEditGroup();
    if (redoHistory.empty()) {
        return;
    }
    auto change = std::move(redoHistory.back());
    redoHistory.pop_back();
    markdownPairs = change.pairsAfter;
    applyEdit(change.at, change.removed.size(), change.inserted);
    cursor = change.cursorAfter;
    anchor = change.anchorAfter;
    undoHistory.push_back(std::move(change));
}

void Document::reset(std::string value, std::filesystem::path file)
{
    text = value.compare(0, 3, "\xEF\xBB\xBF") == 0 || value.find('\r') != std::string::npos
        ? normalizeText(value) : std::move(value);
    path = std::move(file);
    move(0);
    undoHistory.clear();
    redoHistory.clear();
    markdownPairs.clear();
    indexLines();
}

bool readMarkdown(const std::filesystem::path& file, std::string& contents)
{
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        return false;
    }
    contents.clear();
    std::array<char, 64 * 1024> buffer;
    while (input.read(buffer.data(), buffer.size())) {
        contents.append(buffer.data(), buffer.size());
    }
    contents.append(buffer.data(), static_cast<std::size_t>(input.gcount()));
    return input.eof() && !input.bad();
}

namespace {

auto processId()
{
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return getpid();
#endif
}

bool writeWithBackup(const std::filesystem::path& file, const std::string& contents,
                     const std::filesystem::path& backup)
{
    const auto suffix = "." + std::to_string(processId()) + ".tmp";
    auto temporary = file;
    temporary += suffix;

    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    output.close();
    std::error_code error;
    if (!output) {
        std::filesystem::remove(temporary, error);
        return false;
    }

    if (!backup.empty()) {
        auto temporaryBackup = backup;
        temporaryBackup += suffix;
        std::filesystem::copy_file(file, temporaryBackup, std::filesystem::copy_options::overwrite_existing, error);
        if (error || !replaceFile(temporaryBackup, backup)) {
            std::filesystem::remove(temporaryBackup, error);
            std::filesystem::remove(temporary, error);
            return false;
        }
    }
    if (replaceFile(temporary, file)) return true;
    std::filesystem::remove(temporary, error);
    return false;
}

} // namespace

bool writeFileAtomically(const std::filesystem::path& file, const std::string& contents)
{
    return writeWithBackup(file, contents, {});
}

MarkdownBackups::MarkdownBackups()
    : suffix(".onimd-" + std::to_string(processId()) + "-" +
             std::to_string(std::chrono::system_clock::now().time_since_epoch().count())) {}

bool MarkdownBackups::save(const std::filesystem::path& file, const std::string& contents)
{
    std::error_code error;
    const bool replacing = std::filesystem::exists(file, error);
    if (error) return false;

    auto backup = std::find_if(backups.begin(), backups.end(), [&](const Backup& entry) {
        return entry.document == file;
    });
    if (backup == backups.end()) {
        if (!replacing) return writeFileAtomically(file, contents);
        auto backupFile = file;
        backupFile += suffix + "-" + std::to_string(backups.size()) + ".bak";
        backups.push_back({file, std::move(backupFile)});
        backup = std::prev(backups.end());
    }
    backup->saved = writeWithBackup(file, contents, replacing ? backup->file : std::filesystem::path{});
    return backup->saved;
}

void MarkdownBackups::renamed(const std::filesystem::path& from, const std::filesystem::path& to)
{
    for (auto& backup : backups) {
        if (backup.document == from) backup.document = to;
    }
}

void MarkdownBackups::discardAfterCleanExit() const
{
    for (const auto& backup : backups) {
        if (!backup.saved) continue;
        std::error_code error;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(backup.document, error))) continue;
        if (std::filesystem::is_regular_file(std::filesystem::symlink_status(backup.file, error))) {
            std::filesystem::remove(backup.file, error);
        }
    }
}
