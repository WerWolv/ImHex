#include <ui/text_editor.hpp>
#include <hex/helpers/logger.hpp>

#include <algorithm>
#include <boost/regex.hpp>

namespace hex::ui {
    using Interval           = TextEditor::Interval;
    using Coordinates        = TextEditor::Range::Coordinates;
    using Range              = TextEditor::Range;
    using Line               = TextEditor::Line;
    using Lines              = TextEditor::Lines;
    using LineIterator       = TextEditor::LineIterator;
    using Range              = TextEditor::Range;
    using FindReplaceHandler = TextEditor::FindReplaceHandler;

    bool Interval::contains(i32 value, Include endsInclusive) const {
        bool result = true;
        if (std::to_underlying(endsInclusive) & std::to_underlying(Include::StartMask)) {
            if (std::to_underlying(endsInclusive) & std::to_underlying(Include::ExtendStart))
                result &= (m_start <= (value + 1));
            else
                result &= m_start <= value;
        } else
            result &= m_start < value;

        if (!result)
            return false;

        if (std::to_underlying(endsInclusive) & std::to_underlying(Include::EndMask)) {
            if (std::to_underlying(endsInclusive) & std::to_underlying(Include::ExtendEnd))
                result &= (value <= (m_end + 1));
            else
                result &= value <= m_end;
        } else
            result &= value < m_end;

        return result;
    }

    bool Interval::contiguous(const Interval &other) const {
        auto gap = m_start - other.m_end;
        if (gap == 0 || gap == 1)
            return true;
        gap = other.m_start - m_end;
        return gap == 0 || gap == 1;
    }

    bool Coordinates::operator==(const Coordinates &o) const {
        return m_line == o.m_line && m_column == o.m_column;
    }

    bool Coordinates::operator!=(const Coordinates &o) const {
        return m_line != o.m_line || m_column != o.m_column;
    }

    bool Coordinates::operator<(const Coordinates &o) const {
        if (m_line != o.m_line)
            return m_line < o.m_line;
        return m_column < o.m_column;
    }

    bool Coordinates::operator>(const Coordinates &o) const {
        if (m_line != o.m_line)
            return m_line > o.m_line;
        return m_column > o.m_column;
    }

    bool Coordinates::operator<=(const Coordinates &o) const {
        return !(*this > o);
    }

    bool Coordinates::operator>=(const Coordinates &o) const {
        return !(*this < o);
    }

    Coordinates Coordinates::operator+(const Coordinates &o) const {
        return {m_line + o.m_line, m_column + o.m_column};
    }

    Coordinates Coordinates::operator-(const Coordinates &o) const {
        return {m_line - o.m_line, m_column - o.m_column};
    }

    Coordinates Coordinates::operator+(const std::string &str) const {
        auto inc = Lines::stringIndexCoords(str.size(), str);
        if (inc.m_line == 0)
            return {m_line, m_column + inc.m_column};
        return {m_line + inc.m_line, inc.m_column};
    }

    Coordinates Coordinates::operator-(const std::string &str) const {
        auto inc = Lines::stringIndexCoords(str.size(), str);
        if (inc.m_line == 0)
            return {m_line, m_column - inc.m_column};
        return {m_line - inc.m_line, inc.m_column};
    }

    bool Range::operator==(const Range &o) const {
        return m_start == o.m_start && m_end == o.m_end;
    }
    bool Range::operator!=(const Range &o) const {
        return m_start != o.m_start || m_end != o.m_end;
    }

    Interval Range::getSelectedLines() const {
        return {m_start.m_line, m_end.m_line};
    }

    // values returned are:
    // m_start = the starting column
    // m_end = m_start plus the number of bytes between the two ends
    Interval Range::getSelectedColumns(Lines *lines) const {
        Range sanitized = lines->lineCoordinates(*this);
        Interval result = InvalidInterval;

        result.m_start = sanitized.m_start.m_column;
        auto resultLength = sanitized.m_end.m_line - sanitized.m_start.m_line;
        for (i32 i = sanitized.m_start.m_line; i <= sanitized.m_end.m_line; i++) {
            auto start = (i == sanitized.m_start.m_line) ? sanitized.m_start.m_column : 0;
            auto end =   (i == sanitized.m_end.m_line)   ? sanitized.m_end.m_column   : lines->m_unfoldedLines[i].size();

            resultLength += end - start;
        }
        result.m_end = result.m_start + resultLength;

        return result;
    }

    bool Range::isSingleLine() const {
        return m_start.m_line == m_end.m_line;
    }

    bool Range::contains(const Range &range, Include endsInclusive) const {
        return contains(range.m_start, endsInclusive) && contains(range.m_end, endsInclusive);
    }

    bool Range::overlaps(const Range &o, Include endsInclusive) const {
        if (endsInclusive == Include::None)
            return m_end >= o.m_start && o.m_end >= m_start;
        return m_end > o.m_start && o.m_end > m_start;
    }

    bool Range::interleaves(const Range &o, Include endsInclusive) const {
        return (contains(o.m_start, endsInclusive) && o.contains(m_end, endsInclusive)) ||
                (o.contains(m_start, endsInclusive) && contains(o.m_end, endsInclusive));
    }

    bool Range::contains(const Coordinates &coordinates, Include endsInclusive) const {
        bool result = true;
        if (std::to_underlying(endsInclusive) & std::to_underlying(Include::StartMask)) {
            if (std::to_underlying(endsInclusive) & std::to_underlying(Include::ExtendStart))
                result &= (m_start <= (coordinates + Coordinates(0, 1)));
            else
                result &= m_start <= coordinates;
        } else
            result &= m_start < coordinates;

        if (!result)
            return false;
        if (std::to_underlying(endsInclusive) & std::to_underlying(Include::EndMask)) {
            if (std::to_underlying(endsInclusive) & std::to_underlying(Include::ExtendEnd))
                result &= (coordinates <= (m_end + Coordinates(0, 1)));
            else
                result &= coordinates <= m_end;
        } else
            result &= coordinates < m_end;

        return result;
    }

    bool Range::containsLine(i32 value, Include endsInclusive) const {
        bool result = true;
        if (std::to_underlying(endsInclusive) & std::to_underlying(Include::StartMask)) {
            if (std::to_underlying(endsInclusive) & std::to_underlying(Include::ExtendStart))
                result &= (m_start.m_line <= (value + 1));
            else
                result &= m_start.m_line <= value;
        } else
            result &= m_start.m_line < value;

        if (!result)
            return false;

        if (std::to_underlying(endsInclusive) & std::to_underlying(Include::EndMask)) {
            if (std::to_underlying(endsInclusive) & std::to_underlying(Include::ExtendEnd))
                result &= (value <= (m_end.m_line + 1));
            else
                result &= value <= m_end.m_line;
        } else
            result &= value < m_end.m_line;

        return result;
    }

    bool Range::containsColumn(Lines *lines, i32 stringIndex, Include endsInclusive) const {
        auto range = lines->getRange(*this);
        Interval rangeStringIndices = {Lines::stringCoordsIndex(m_start, range), Lines::stringCoordsIndex(m_end, range)};
        return rangeStringIndices.contains(stringIndex, endsInclusive);
    }

    bool Range::operator<(const Range &o) const {
        return o.m_end == m_end ? o.m_start < m_start :  m_end < o.m_end;
    }

    bool Range::operator>(const Range &o) const {
        return o.m_end == m_end ? o.m_start > m_start : m_end > o.m_end;
    }

    bool Range::operator<=(const Range &o) const {
        return !(*this > o);
    }

    bool Range::operator>=(const Range &o) const {
        return !(*this < o);
    }

    Range Range::operator+(const Range &o) const  {
        Coordinates newStart = m_start + o.m_start;
        Coordinates newEnd = m_end + o.m_end;
        return {newStart, newEnd};
    };

    Range Range::operator-(const Range &o) const  {
        Coordinates newStart = m_start - o.m_start;
        Coordinates newEnd = m_end - o.m_end;
        return {newStart, newEnd};
    };

    bool Line::operator==(const Line &line) const {
        return m_chars == line.m_chars && m_colors == line.m_colors && m_flags == line.m_flags &&
               m_colorized == line.m_colorized && m_lineMaxColumn == line.m_lineMaxColumn;
    }

    bool Line::operator!=(const Line &line) const {
        return m_chars != line.m_chars || m_colors != line.m_colors || m_flags != line.m_flags ||
               m_colorized != line.m_colorized || m_lineMaxColumn != line.m_lineMaxColumn;
    }

    char LineIterator::operator*() {
        return *m_charsIter;
    }

    LineIterator &LineIterator::operator++() {
        ++m_charsIter;
        ++m_colorsIter;
        ++m_flagsIter;
        return *this;
    }

    LineIterator &LineIterator::operator=(const LineIterator &other) = default;

    bool LineIterator::operator!=(const LineIterator &other) const {
        return m_charsIter != other.m_charsIter || m_colorsIter != other.m_colorsIter ||
               m_flagsIter != other.m_flagsIter;
    }

    bool LineIterator::operator==(const LineIterator &other) const {
        return m_charsIter == other.m_charsIter && m_colorsIter == other.m_colorsIter &&
               m_flagsIter == other.m_flagsIter;
    }

    LineIterator LineIterator::operator+(i32 n) {
        LineIterator iter = *this;
        iter.m_charsIter += n;
        iter.m_colorsIter += n;
        iter.m_flagsIter += n;
        return iter;
    }

    i32 LineIterator::operator-(LineIterator l) {
        return m_charsIter - l.m_charsIter;
    }

    LineIterator Line::begin() const {
        LineIterator iter;
        iter.m_charsIter = m_chars.begin();
        iter.m_colorsIter = m_colors.begin();
        iter.m_flagsIter = m_flags.begin();
        return iter;
    }

    LineIterator Line::end() const {
        LineIterator iter;
        iter.m_charsIter = m_chars.end();
        iter.m_colorsIter = m_colors.end();
        iter.m_flagsIter = m_flags.end();
        return iter;
    }

    LineIterator Line::begin() {
        LineIterator iter;
        iter.m_charsIter = m_chars.begin();
        iter.m_colorsIter = m_colors.begin();
        iter.m_flagsIter = m_flags.begin();
        return iter;
    }

    LineIterator Line::end() {
        LineIterator iter;
        iter.m_charsIter = m_chars.end();
        iter.m_colorsIter = m_colors.end();
        iter.m_flagsIter = m_flags.end();
        return iter;
    }

    Line &Line::operator=(const Line &line) = default;

    Line &Line::operator=(Line &&line) noexcept {
        m_chars = std::move(line.m_chars);
        m_colors = std::move(line.m_colors);
        m_flags = std::move(line.m_flags);
        m_colorized = line.m_colorized;
        m_lineMaxColumn = line.m_lineMaxColumn;
        m_lineIndex = line.m_lineIndex;
        return *this;
    }

    std::string::size_type Line::size(LinePart part) const {
        if (part == LinePart::Utf8)
            return TextEditor::stringCharacterCount(m_chars);
        else if (part == LinePart::TabbedChars)
            return TextEditor::stringCharacterCount(replaceSpacesWithTabs());
        else if (part == LinePart::Colors)
            return m_colors.size();
        else if (part == LinePart::Flags)
            return m_flags.size();
        else if (part == LinePart::DelimiterFlags)
            return m_flags.size();
        else if (part == LinePart::TabCommentDirectiveFlags)
            return m_flags.size();
        return m_chars.size();
    }

    char Line::front(LinePart linePart) const {
        auto str = part(linePart);
        if (!str.empty())
            return str.front();
        return 0x00;
    }

    std::string Line::frontUtf8(LinePart linePart) const {
        auto str = part(linePart);
        if (!str.empty())
            return str.substr(0, TextEditor::utf8CharLength(m_chars[0]));
        return "";
    }

    void Line::push_back(char c) {
        m_chars.push_back(c);
        m_colors.push_back(0x00);
        m_flags.push_back(0x00);
        m_colorized = false;
        m_lineMaxColumn = -1;
    }

    bool Line::empty() const {
        return m_chars.empty();
    }

    std::string Line::substr(u64 start, u64 length, LinePart linePart) const {
        auto size = m_chars.size();
        if (linePart != LinePart::Utf8) {
            if (start >= size || m_colors.size() != size || m_flags.size() != size)
                return "";
            if (length == (u64) -1 || start + length >= size)
                length = size - start;
            if (length == 0)
                return "";

            auto str = part(linePart);
            return str.substr(start, length);
        } else {
            u64 maxColumn = this->maxColumn();
            if (start >= maxColumn)
                return "";
            if (length == (u64) -1 || start + length >= maxColumn)
                length = maxColumn - start;
            if (length == 0)
                return "";

            u64 utf8Start = 0;
            for (u64 utf8Index = 0; utf8Index < start; ++utf8Index) {
                utf8Start += TextEditor::utf8CharLength(m_chars[utf8Start]);
            }
            u64 utf8Length = 0;
            for (u64 utf8Index = 0; utf8Index < length; ++utf8Index) {
                utf8Length += TextEditor::utf8CharLength(m_chars[utf8Start + utf8Length]);
            }
            return m_chars.substr(utf8Start, utf8Length);
        }
    }

    Line Line::subLine(u64 start, u64 length) {
        auto size = m_chars.size();
        if (start >= size)
            return const_cast<Line &>(s_emptyLine);
        if (m_colors.size() != size)
            m_colors.resize(size, 0x00);
        if (m_flags.size() != size)
            m_flags.resize(size, 0x00);
        if (length == (u64) -1 || start + length >= size)
            length = size - start;
        if (length == 0)
            return const_cast<Line &>(s_emptyLine);

        std::string chars = m_chars.substr(start, length);
        std::string colors = m_colors.substr(start, length);
        std::string flags = m_flags.substr(start, length);
        Line result(chars, colors, flags);
        result.m_colorized = m_colorized;
        result.m_lineIndex = m_lineIndex;
        result.maxColumn();
        return result;
    }

    char Line::at(u64 index, LinePart part) const {
        auto chars = this->part(part);
        auto charsSize = chars.size();
        if (charsSize == 0)
            return '\0';
        i64 signedIndex = static_cast<i64>(index);
        signedIndex = mod(signedIndex, charsSize);
        return chars[signedIndex];
    }

    char Line::operator[](u64 index) const {
        auto charsSize = static_cast<i64>(m_chars.size());
        if (charsSize == 0)
            return '\0';
        i64 signedIndex = static_cast<i64>(index);
        signedIndex = mod(signedIndex, charsSize);
        return m_chars[signedIndex];
    }

    std::string Line::at(i64 index) const {
        i64 utf8Length = TextEditor::stringCharacterCount(m_chars);
        if (utf8Length == 0)
            throw std::out_of_range("Line::at: index out of range");
        index = mod(index, utf8Length);
        i64 utf8Start = 0;
        for (i64 utf8Index = 0; utf8Index < index; ++utf8Index) {
            if (utf8Start >= (i64) m_chars.size())
                throw std::out_of_range("Line::at: index out of range");
            utf8Start += TextEditor::utf8CharLength(m_chars[utf8Start]);
        }
        i64 utf8CharLen = TextEditor::utf8CharLength(m_chars[utf8Start]);
        if (utf8Start + utf8CharLen > (i64) m_chars.size())
            throw std::out_of_range("Line::at: incomplete UTF-8 character at index");
        return m_chars.substr(utf8Start, utf8CharLen);
    }

    // C++ can't overload functions based on return type, so use any type other
    // than u64 to avoid ambiguity.
    std::string Line::operator[](i64 index) const {
        i64 utf8Length = TextEditor::stringCharacterCount(m_chars);
        if (utf8Length == 0)
            return "";
        index = mod(index, utf8Length);
        i64 utf8Start = 0;
        for (i64 utf8Index = 0; utf8Index < index; ++utf8Index) {
            utf8Start += TextEditor::utf8CharLength(m_chars[utf8Start]);
        }
        i64 utf8CharLen = TextEditor::utf8CharLength(m_chars[utf8Start]);
        if (utf8Start + utf8CharLen > (i64) m_chars.size())
            utf8CharLen = m_chars.size() - utf8Start;
        return m_chars.substr(utf8Start, utf8CharLen);
    }

    std::string Line::part(LinePart part) const {
        if (part == LinePart::Chars || part == LinePart::Utf8)
            return m_chars;
        if (part == LinePart::Colors)
            return m_colors;
        if (part == LinePart::Flags)
            return m_flags;
        if (part == LinePart::DelimiterFlags) {
            std::string result;
            for (char f : m_flags) {
               result.push_back(f >> delimiterShift);
            }
            return result;
        }
        if (part == LinePart::TabCommentDirectiveFlags) {
            std::string result;
            for (char f : m_flags) {
               result.push_back(f & mask);
            }
            return result;
        }
        if (part == LinePart::TabbedChars) {
            return replaceSpacesWithTabs();
        }

        return "";
    }

    void Line::append(const char *text) {
        append(std::string(text));
    }

    void Line::append(const char text) {
        append(std::string(1, text));
    }

    void Line::append(const std::string &text) {
        Line line(text);
        append(line);
    }

    void Line::append(const Line &line) {
        append(line.begin(), line.end());
    }

    void Line::append(LineIterator begin, LineIterator end) {
        if (begin.m_charsIter < end.m_charsIter) {
            m_chars.append(begin.m_charsIter, end.m_charsIter);
            m_lineMaxColumn = -1;
        }
        if (begin.m_colorsIter < end.m_colorsIter)
            m_colors.append(begin.m_colorsIter, end.m_colorsIter);
        if (begin.m_flagsIter < end.m_flagsIter)
            m_flags.append(begin.m_flagsIter, end.m_flagsIter);
        m_colorized = false;
    }

    void Line::insert(LineIterator iter, const std::string &text) {
        insert(iter, text.begin(), text.end());
    }

    void Line::insert(LineIterator iter, const char text) {
        insert(iter, std::string(1, text));
    }

    void Line::insert(LineIterator iter, strConstIter beginString, strConstIter endString) {
        Line line(std::string(beginString, endString));
        insert(iter, line);
    }

    void Line::insert(LineIterator iter, const Line &line) {
        insert(iter, line.begin(), line.end());
    }

    void Line::insert(LineIterator iter, LineIterator beginLine, LineIterator endLine) {
        if (iter == end())
            append(beginLine, endLine);
        else {
            m_chars.insert(iter.m_charsIter, beginLine.m_charsIter, endLine.m_charsIter);
            m_colors.insert(iter.m_colorsIter, beginLine.m_colorsIter, endLine.m_colorsIter);
            m_flags.insert(iter.m_flagsIter, beginLine.m_flagsIter, endLine.m_flagsIter);
            m_colorized = false;
            m_lineMaxColumn = -1;
        }
    }

    void Line::erase(LineIterator begin) {
        m_chars.erase(begin.m_charsIter);
        m_colors.erase(begin.m_colorsIter);
        m_flags.erase(begin.m_flagsIter);
        m_colorized = false;
        m_lineMaxColumn = -1;
    }

    void Line::erase(LineIterator begin, u64 count) {
        u64 maxCount = m_chars.size() - (begin.m_charsIter - m_chars.begin());
        if (count == (u64) -1)
            count = maxCount;
        else
            count = std::min(count, maxCount);
        m_chars.erase(begin.m_charsIter, begin.m_charsIter + count);
        m_colors.erase(begin.m_colorsIter, begin.m_colorsIter + count);
        m_flags.erase(begin.m_flagsIter, begin.m_flagsIter + count);
        m_colorized = false;
        m_lineMaxColumn = -1;
    }

    // erase using character (utf-8) index, not byte index
    void Line::erase(i64 start, i64 length) {
        i64 M = maxColumn();
        start = mod(start, M + 1);
        i64 maxCount = M - start;
        if (length == -1)
            length = maxCount;
        else
            length = std::min(length, maxCount);

        if (M <= 0 || start < 0 || length <= 0)
            return;
        i64 utf8Start = 0;
        for (i64 utf8Index = 0; utf8Index < start; ++utf8Index) {
            utf8Start += TextEditor::utf8CharLength(m_chars[utf8Start]);
        }
        i64 utf8Length = 0;
        for (i64 utf8Index = 0; utf8Index < length; ++utf8Index) {
            utf8Length += TextEditor::utf8CharLength(m_chars[utf8Start + utf8Length]);
        }
        utf8Length = std::min(utf8Length, (i64)m_chars.size() - utf8Start);
        erase(begin() + utf8Start, utf8Length);
    }

    void Line::clear() {
        m_chars.clear();
        m_colors.clear();
        m_flags.clear();
        m_colorized = false;
        m_lineMaxColumn = -1;
    }

    void Line::setLine(const std::string &text) {
        m_chars = text;
        m_colors = std::string(text.size(), 0x00);
        m_flags = std::string(text.size(), 0x00);
        m_colorized = false;
        m_lineMaxColumn = -1;
    }

    void Line::setLine(const Line &text) {
        m_chars = text.m_chars;
        m_colors = text.m_colors;
        m_flags = text.m_flags;
        m_colorized = text.m_colorized;
        m_lineMaxColumn = text.m_lineMaxColumn;
    }

    bool Line::needsUpdate() const {
        return !m_colorized;
    }

    Interval &Interval::operator=(const Interval &interval) = default;

    Interval &Interval::operator=(Interval &&interval) noexcept {
        m_start = interval.m_start;
        m_end = interval.m_end;
        return *this;
    }

    bool TextEditor::ActionableBox::trigger() {
        auto mousePos = ImGui::GetMousePos();
        return mousePos.y < m_maxY && mousePos.x > m_box.Min.x && mousePos.x < m_box.Max.x &&
            mousePos.y >= m_box.Min.y && mousePos.y <= m_box.Max.y;
    }

    void TextEditor::ActionableBox::shiftBoxVertically(float lineCount, float lineHeight) {
        m_box.Min.y += lineCount * lineHeight;
        m_box.Max.y += lineCount * lineHeight;
    }

    void TextEditor::ErrorHoverBox::callback()  {
        ImGui::BeginTooltip();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.2f, 0.2f, 1.0f));
        ImGui::Text("Error at line %d:", m_pos.m_line + 1);
        ImGui::PopStyleColor();
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.2f, 1.0f));
        ImGui::TextUnformatted(m_errorText.c_str());
        ImGui::PopStyleColor();
        ImGui::EndTooltip();
    }

    TextEditor *TextEditor::getSourceCodeEditor() {
        if (m_sourceCodeEditor != nullptr)
            return m_sourceCodeEditor;
        return this;
    }

    bool TextEditor::isEmpty()  {
        return m_lines.isEmpty();
    }

    bool Lines::isEmpty()  {
        auto size = m_unfoldedLines.size();
        if (size > 1)
            return false;
        if (size == 0)
            return true;
        return m_unfoldedLines.at(0).empty();
    }

    bool TextEditor::EditorState::operator==(const EditorState &o) const {
        return m_selection == o.m_selection && m_cursorPosition == o.m_cursorPosition;
    }

    void Lines::selectWordUnderCursor() {
        auto wordStart = findWordStart(m_state.m_cursorPosition);
        setSelection(Range(wordStart, findWordEnd(wordStart)));
    }

    void TextEditor::selectLineUnderCursor() {
        auto coordinates = m_lines.m_state.m_cursorPosition;
        auto lineIndex = rowToLineIndex(lineIndexToRow(coordinates.m_line));
        auto maxColumn = m_lines.lineMaxColumn(lineIndex);
        m_lines.m_state.m_selection.m_start = m_lines.foldedToUnfoldedCoords(Coordinates(lineIndex, 0));
        m_lines.m_state.m_selection.m_end = m_lines.foldedToUnfoldedCoords(Coordinates(lineIndex, maxColumn));
        m_lines.resetInteractiveSelection();
    }

    void TextEditor::selectAll() {
        setSelection(Range({0, 0}, m_lines.lineCoordinates(-1, -1)));
    }

    bool Lines::hasSelection()  {
        return !getSelectedText().empty();
    }

    void Lines::swapSelectionEnds() {
        if (m_state.m_cursorPosition == m_interactiveSelection.m_end) {
            m_interactiveSelection.m_end = m_interactiveSelection.m_start;
            m_interactiveSelection.m_start = m_state.m_cursorPosition;
            m_state.m_cursorPosition = m_interactiveSelection.m_end;
            setSelection(m_interactiveSelection);
        } else if (m_state.m_cursorPosition == m_interactiveSelection.m_start) {
            m_interactiveSelection.m_start = m_interactiveSelection.m_end;
            m_interactiveSelection.m_end = m_state.m_cursorPosition;
            m_state.m_cursorPosition = m_interactiveSelection.m_start;
            setSelection(m_interactiveSelection);
        } else if (m_state.m_cursorPosition == m_state.m_selection.m_end) {
            m_state.m_selection.m_end = m_state.m_selection.m_start;
            m_state.m_selection.m_start = m_state.m_cursorPosition;
            m_state.m_cursorPosition = m_state.m_selection.m_end;
        } else if (m_state.m_cursorPosition == m_state.m_selection.m_start) {
            m_state.m_selection.m_start = m_state.m_selection.m_end;
            m_state.m_selection.m_end = m_state.m_cursorPosition;
            m_state.m_cursorPosition = m_state.m_selection.m_start;
        }
    }


    void TextEditor::swapSelectionEnds() {
        m_lines.swapSelectionEnds();
    }

    void TextEditor::handleKeyboardInputs() {
        ImGuiIO &io = ImGui::GetIO();

        // command => Ctrl
        // control => Super
        // option  => Alt
        auto ctrl = io.KeyCtrl;
        auto alt = io.KeyAlt;
        auto shift = io.KeyShift;

        if (ImGui::IsWindowFocused()) {
            if (ImGui::IsWindowHovered())
                ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);

            io.WantCaptureKeyboard = true;
            io.WantTextInput = true;

            if (!m_lines.m_readOnly && !ctrl && !shift && !alt && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)))
                m_lines.insertNewline();
            else if (!m_lines.m_readOnly && !ctrl && !alt && ImGui::IsKeyPressed(ImGuiKey_Tab))
                m_lines.insertTab(shift);

            if (!m_lines.m_readOnly && !io.InputQueueCharacters.empty()) {
                for (i32 i = 0; i < io.InputQueueCharacters.Size; i++) {
                    auto c = io.InputQueueCharacters[i];
                    if (c != 0 && (c == '\n' || c >= 32)) {
                        insertCharacter(c);
                    }
                }
                io.InputQueueCharacters.resize(0);
            }
        }
    }

    void TextEditor::handleMouseInputs() {
        ImGuiIO &io = ImGui::GetIO();
        auto shift = io.KeyShift;
        auto ctrl = io.ConfigMacOSXBehaviors ? io.KeyAlt : io.KeyCtrl;
        auto alt = io.ConfigMacOSXBehaviors ? io.KeyCtrl : io.KeyAlt;

        if (!alt) {
            auto click = ImGui::IsMouseClicked(0);
            auto doubleClick = ImGui::IsMouseDoubleClicked(0);
            auto rightClick = ImGui::IsMouseClicked(1);
            auto t = ImGui::GetTime();
            auto tripleClick = click && !doubleClick && (m_lastClick != -1.0f && (t - m_lastClick) < io.MouseDoubleClickTime);
            bool resetBlinking = false;

            auto window = ImGui::GetCurrentWindow();
            auto barSize = ImGui::GetStyle().ScrollbarSize;
            auto rectMin = window->Pos;
            auto rectMax = rectMin + window->Size - ImVec2(m_scrollY ? barSize : 0, m_scrollX ? barSize : 0);
            rectMin.y -= m_lines.m_charAdvance.y;

            if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(rectMin, rectMax, false)) {

                auto coordinates = screenPosCoordinates(ImGui::GetMousePos());
                if (coordinates == Invalid)
                    return;

                /*
                Left mouse button triple click
                */
                if (tripleClick) {
                    if (!ctrl) {
                        m_lines.m_state.m_cursorPosition = coordinates;
                        selectLineUnderCursor();
                    }

                    m_lastClick = -1.0f;
                    resetBlinking = true;
                }

                /*
                Left mouse button double click
                */
                else if (doubleClick) {
                    if (!ctrl) {
                        m_lines.setEditorState(coordinates);
                        selectWordUnderCursor();
                    }

                    m_lastClick = (float) ImGui::GetTime();
                    resetBlinking = true;
                }

                /*
                Left mouse button click
                */
                else if (click) {
                    if (ctrl) {
                        m_lines.setEditorState(coordinates);
                        selectWordUnderCursor();
                    } else if (shift)
                        m_lines.setEditorState(coordinates, false);
                    else
                        m_lines.setEditorState(coordinates);

                    m_lines.resetCursorBlinkTime();
                    m_lines.ensureCursorVisible();
                    m_lastClick = (float) ImGui::GetTime();
                } else if (rightClick) {
                    auto cursorPosition = coordinates;

                    if (!m_lines.hasSelection() || !m_lines.m_state.m_selection.contains(cursorPosition, Include::Both))
                        m_lines.setEditorState(cursorPosition);

                    resetBlinking = true;
                    m_raiseContextMenu = true;
                    ImGui::SetWindowFocus();
                }
                // Mouse left button dragging (=> update selection)
                else if (ImGui::IsMouseDragging(0) && ImGui::IsMouseDown(0)) {
                    auto active_id = ImGui::GetActiveID();

                    if (active_id != 0 && (active_id == ImGui::GetWindowScrollbarID(window, ImGuiAxis_X) || active_id == ImGui::GetWindowScrollbarID(window, ImGuiAxis_Y)))
                        return;

                    io.WantCaptureMouse = true;
                    m_lines.setEditorState(coordinates, false);
                    m_lines.ensureCursorVisible();
                    resetBlinking = true;
                }
                if (resetBlinking)
                    m_lines.resetCursorBlinkTime();
            }
        }
    }

    bool Lines::isTrueMatchingDelimiter() {
        auto nearCoords = m_matchedDelimiter.m_nearCursor;
        auto matchedCoords = m_matchedDelimiter.m_matched;
        if (nearCoords.m_line >= size() || matchedCoords.m_line >= size())
            return false;
        i32 nearLineSize = m_unfoldedLines[nearCoords.m_line].size();
        i32 matchedLineSize = m_unfoldedLines[matchedCoords.m_line].size();
        if (nearCoords.m_column >= nearLineSize || matchedCoords.m_column >= matchedLineSize)
            return false;
        auto nearColIndex = lineCoordsIndex(nearCoords);
        auto matchedColIndex = lineCoordsIndex(matchedCoords);
        Flags nearFlag(m_unfoldedLines[nearCoords.m_line].m_flags[nearColIndex]);
        Flags matchedFlag(m_unfoldedLines[matchedCoords.m_line].m_flags[matchedColIndex]);
        return nearFlag.operator u8() == static_cast<u8>(Line::DelimiterValues::EndClosedNotActionable) && matchedFlag.operator u8() == static_cast<u8>(Line::DelimiterValues::EndClosedNotActionable);
    }

    void FindReplaceHandler::selectFound(i32 found, bool toRender) {
        auto byteIndex = m_matches[found].byteIndex;
        auto length = m_matches[found].length;
        m_lines->setSelection(m_lines->selectionIndexCoords(byteIndex, length));
        m_lines->setCursorPosition();

        if (toRender) {
            m_lines->setUnfoldIfNeeded(true);
            m_lines->ensureSelectionNotFolded();
            m_lines->ensureCursorVisible();
        }
    }

    void FindReplaceHandler::exclude() {
        if (m_dirty) {
            auto errorCode = static_cast<i32>(findAllMatches());
            if (errorCode <= 0)
                return;
        }
        i32 count = m_matches.size();

        if (count == 0) {
            return;
        }
        if (m_currentIndex < -count || m_currentIndex >= count)
            m_currentIndex = m_currentIndex % count;
        auto byteIndex = m_matches[m_currentIndex].byteIndex;
        auto length = m_matches[m_currentIndex].length;
        auto selIdxCoords = m_lines->selectionIndexCoords(byteIndex, length);
        if (m_lines->getSelection() == selIdxCoords) {
            m_matches[m_currentIndex].excluded = true;
            m_excludedMatches.push_back({m_matches[m_currentIndex], m_currentIndex});
        }
    }

    void FindReplaceHandler::include() {
        if (m_dirty) {
            auto errorCode = static_cast<i32>(findAllMatches());
            if (errorCode <= 0)
                return;
        }
        i32 count = m_matches.size();

        if (count == 0) {
            return;
        }
        if (m_excludedMatches.m_entries.empty())
            return;
        if (m_currentIndex < -count || m_currentIndex >= count)
            m_currentIndex = m_currentIndex % count;
        auto byteIndex = m_matches[m_currentIndex].byteIndex;
        auto length = m_matches[m_currentIndex].length;
        if (!m_matches[m_currentIndex].excluded)
            return;
        auto selIdxCoords = m_lines->selectionIndexCoords(byteIndex, length);
        if (m_lines->getSelection() == selIdxCoords) {
            ExcludedMatch excludedMatch{m_matches[m_currentIndex], m_currentIndex};
            auto it = std::find(m_excludedMatches.m_entries.begin(), m_excludedMatches.m_entries.end(), excludedMatch);
            if (it != m_excludedMatches.m_entries.end()) {
                m_matches[m_currentIndex].excluded = false;
                m_excludedMatches.m_entries.erase(it);
            }
        }
    }

// The returned index is shown in the form
//  'index of count' so 1 based
    i32 FindReplaceHandler::findMatch(bool toReplace) {
        if (m_dirty) {
            auto errorCode = static_cast<i32>(findAllMatches());
            if (errorCode <= 0)
                return errorCode;
        }
        i32 count = m_matches.size();

        if (count == 0)
            return static_cast<i32>(m_lastError);

        if (m_currentIndex < -count || m_currentIndex >= count)
            m_currentIndex = m_currentIndex % count;

        auto byteIndex = m_matches[m_currentIndex].byteIndex;
        auto length = m_matches[m_currentIndex].length;
        if (m_lines->getSelection() == m_lines->selectionIndexCoords(byteIndex, length)) {
            if (!toReplace)
                m_currentIndex = (m_currentIndex + (m_forward ? 1 : -1) + count) % count;
            selectFound(m_currentIndex);
            return m_currentIndex + 1;

        } else {
            Coordinates targetPos;
            if (m_lines->hasSelection())
                targetPos = m_forward ? m_lines->m_state.m_selection.m_end :  m_lines->m_state.m_selection.m_start;
            else
                targetPos = m_lines->m_state.m_cursorPosition;

            i64 targetByteIndex = m_lines->sourceCoordsIndex(targetPos);
            if (m_forward) {
                if (targetByteIndex > m_matches[count - 1].byteIndex) {
                    selectFound(0);
                    m_currentIndex = 0;
                    return 1;
                }
                for (i32 i = 0; i < count; i++) {
                    if (targetByteIndex <= m_matches[i].byteIndex) {
                        selectFound(i);
                        m_currentIndex = i;
                        return i + 1;
                    }
                }
            } else {
                if (targetByteIndex <= m_matches[0].byteIndex) {
                    selectFound(count - 1);
                    m_currentIndex = count - 1;
                    return count;
                }
                for (i32 i = count - 1; i >= 0; i--) {
                    if (targetByteIndex > m_matches[i].byteIndex) {
                        selectFound(i);
                        m_currentIndex = i;
                        return i + 1;
                    }
                }
            }
            return 0;
        }
    }

    std::string escapeMetaChars(const std::string &s) {
        static const char metacharacters[] = R"(\.^$-+()[]{}|?*)";
        std::string out;
        out.reserve(s.size());
        if (s.empty())
            return {};
        for (auto ch: s) {
            if (strchr(metacharacters, ch))
                out.push_back('\\');
            out.push_back(ch);
        }
        return out;
    }

// Create a string that escapes special characters
// and separate word from non word
    std::string make_wholeWord(const std::string &s) {
        if (s.empty())
            return {};
        std::string out = "\\b" + s + "\\b";
        return out;
    }

    std::string setCaseInsensitive(const std::string &s) {
        if (s.empty())
            return {};
        std::string out = "(?i)" + s;
        return out;
    }

    bool FindReplaceHandler::setFindWord(const std::string &findWord) {
        if (findWord != m_findWord) {
            markDirty();
            m_findWord = findWord;
            return true;
        }
        return false;
    }

    bool FindReplaceHandler::setReplaceWord(const std::string &replaceWord) {
        if (replaceWord != m_replaceWord) {
            markDirty();
            m_replaceWord = replaceWord;
            return true;
        }
        return false;
    }

    bool FindReplaceHandler::setMatchCase(bool matchCase) {
        if (matchCase != m_matchCase) {
            m_matchCase = matchCase;
            markDirty();
            return true;
        }
        return false;
    }

    bool FindReplaceHandler::setWholeWord(bool wholeWord) {
        if (wholeWord != m_wholeWord) {
            m_wholeWord = wholeWord;
            markDirty();
            return true;
        }
        return false;
    }


    bool FindReplaceHandler::setFindRegEx(bool findRegEx) {
        if (findRegEx != m_findRegEx) {
            m_findRegEx = findRegEx;
            markDirty();
            return true;
        }
        return false;
    }

/*
    void TextEditor::computeLPSArray(const std::string &pattern, std::vector<i32> & lps) {
        i32 length = 0; // length of the previous longest prefix suffix
        i32 i = 1;
        lps[0] = 0; // lps[0] is always 0
        i32 patternLength = pattern.length();

        while (i < patternLength) {
            if (pattern[i] == pattern[length]) {
                length++;
                lps[i] = length;
                i++;
            } else {
                if (length != 0)
                    length = lps[length - 1];
                else {
                    lps[i] = 0;
                    i++;
                }
            }
        }
    }

    std::vector<i32> TextEditor::KMPSearch(const std::string& text, const std::string& pattern) {
        i32 textLength = text.length();
        i32 patternLength = pattern.length();
        std::vector<i32> result;
        std::vector<i32> lps(patternLength);
        computeLPSArray(pattern, lps);

        i32 textIndex = 0;
        i32 patternIndex = 0;

        while (textIndex < textLength) {
            if (pattern[patternIndex] == text[textIndex]) {
                textIndex++;
                patternIndex++;
            }

            if (patternIndex == patternLength) {
                result.push_back(textIndex - patternIndex);
                patternIndex = lps[patternIndex - 1];
            } else if (textIndex < textLength && pattern[patternIndex] != text[textIndex]) {
                if (patternIndex != 0)
                    patternIndex = lps[patternIndex - 1];
                else
                    textIndex++;
            }
        }
        return result;
    }*/

// Performs actual search to fill mMatches
    TextEditor::FindReplaceHandler::ErrorCode FindReplaceHandler::search(const std::string &needle,const std::string &haystack) {
        if (needle.empty())
            return ErrorCode::EmptyFindWord;

        if (haystack.empty())
            return ErrorCode::NothingToSearch;

        i64 targetByteIndex;
        if (m_lines->hasSelection())
            targetByteIndex = m_lines->sourceCoordsIndex(m_forward ? m_lines->m_state.m_selection.m_start :  m_lines->m_state.m_selection.m_end);
        else
            targetByteIndex = m_lines->sourceCoordsIndex(m_lines->m_state.m_cursorPosition);

        boost::regex regularExpression;
        if (getFindRegEx()) {
            try {
                regularExpression.assign(needle);
            } catch (const boost::regex_error &e) {
                hex::log::error("Error in regular expression: {}", e.what());
                return ErrorCode::InvalidRegEx;
            }
        } else if (getWholeWord()) {
            try {
                if (!getMatchCase())
                    regularExpression.assign(setCaseInsensitive(make_wholeWord(escapeMetaChars(needle))));
                else
                    regularExpression.assign(make_wholeWord(escapeMetaChars(needle)));
            } catch (const boost::regex_error &e) {
                hex::log::error("Error in regular expression: {}", e.what());
                return ErrorCode::InvalidRegEx;
            }
        } else {
            try {
                if (!getMatchCase())
                    regularExpression.assign(setCaseInsensitive(escapeMetaChars(needle)));
                else
                    regularExpression.assign(escapeMetaChars(needle));
            } catch (const boost::regex_error &e) {
                hex::log::error("Error in regular expression: {}", e.what());
                return ErrorCode::InvalidRegEx;
            }
        }

        boost::sregex_iterator regularExpressionIterator = boost::sregex_iterator(haystack.begin(), haystack.end(), regularExpression);
        boost::sregex_iterator end;

        if (regularExpressionIterator == end)
            return ErrorCode::NoMatches;
        auto size = regularExpressionIterator->size();
        m_matches.reserve(size);
        bool foundTarget = false;
        m_matches.push_back({false, regularExpressionIterator->position(), regularExpressionIterator->length()});
        if (targetByteIndex <= m_matches[0].byteIndex) {
            m_currentIndex = 0;
            foundTarget = true;
        }

        while (true) {
            ++regularExpressionIterator;
            if (regularExpressionIterator == end)
                break;
            m_matches.push_back({false, regularExpressionIterator->position(), regularExpressionIterator->length()});
            if (targetByteIndex <= m_matches.back().byteIndex && !foundTarget) {
                m_currentIndex = (i32) (m_matches.size() - 1);
                foundTarget = true;
            }

        }
        if (targetByteIndex > m_matches.back().byteIndex && !foundTarget)
            m_currentIndex = 0;
        return  ErrorCode::NoError;
    }

    TextEditor::FindReplaceHandler::ErrorCode FindReplaceHandler::findAllMatches() {

        if (!m_dirty)
            return m_lastError;

        m_matches.clear();
        m_lastError = search(m_findWord, m_lines->getText(Line::LinePart::TabbedChars));

        if (static_cast<i32>(m_lastError) > 0)
            m_dirty = false;
        return m_lastError;
   }


    i32 FindReplaceHandler::replaceNext() {
        if (m_matches.empty() )
            return static_cast<i32>(m_lastError);

        if (m_findWord.empty())
            return static_cast<i32>(ErrorCode::EmptyFindWord);

        if (m_findWord == m_replaceWord)
            return 0;

        auto state = m_lines->m_state;
        auto matchIndex = findMatch(true);
        if (matchIndex > 0) {
            UndoRecord u;
            u.m_before = state;
            u.m_removedText = m_lines->getSelectedText();
            u.m_removedPlace = m_lines->m_state.m_selection.m_start;
            m_lines->deleteSelection();
            if (getFindRegEx()) {
                std::string replacedText = boost::regex_replace(m_lines->getText(), boost::regex(m_findWord), m_replaceWord, boost::regex_constants::format_first_only | boost::regex_constants::format_no_copy);
                u.m_addedText = replacedText;
            } else
                u.m_addedText = m_replaceWord;

            u.m_addedPlace = m_lines->lineCoordinates(m_lines->m_state.m_cursorPosition);
            m_lines->insertText(u.m_addedText);

            m_lines->advance(m_lines->m_state.m_cursorPosition);
            m_lines->setCursorPosition();

            u.m_after = state;
            m_undoRecords.emplace_back(std::move(u));
            m_lines->m_textChanged = true;
            m_dirty = true;

            return matchIndex;
        }
        m_lines->m_state = state;
        return matchIndex;
    }

    void FindReplaceHandler::resetExcludedMatches() {
        for (auto &entry : m_matches.m_entries)
            entry.excluded = false;

        m_excludedMatches.m_entries.clear();
    }

    void FindReplaceHandler::restoreExcludedMatches() {
        for (auto &entry: m_excludedMatches.m_entries) {
            if (entry.index == m_matches.size()) {
                entry = {m_matches[entry.index-1], entry.index-1};
                m_matches[entry.index].excluded = true;
                continue;
            }
            auto &match = m_matches[entry.index];
            if (match.byteIndex != entry.byteIndex || match.length != entry.length) {
                entry = {m_matches[entry.index-1], entry.index-1};
                m_matches[entry.index].excluded = true;
            } else
                match.excluded = true;
        }
    }

    i32 FindReplaceHandler::replace() {
        if (m_dirty) {
            auto errorCode = static_cast<i32>(findAllMatches());
            if (errorCode <= 0)
                return errorCode;
        }
        bool forward = m_forward;
        m_forward = true;
        m_undoRecords.clear();
        replaceNext();
        m_lines->addUndo(m_undoRecords);

        auto errorCode = static_cast<i32>(findAllMatches());
        if (errorCode <= 0)
            return errorCode;
        restoreExcludedMatches();
        i32 result = findMatch();
        m_lines->ensureCursorVisible();
        ImGui::SetKeyboardFocusHere(0);
        m_forward = forward;
        return result;
    }

    i32 FindReplaceHandler::replaceAll() {
        if (m_dirty) {
            auto errorCode = static_cast<i32>(findAllMatches());
            if (errorCode <= 0)
                return errorCode;
        }

        u32 count = m_matches.size();
        m_undoRecords.clear();
        auto state = m_lines->m_state;
        bool forward = m_forward;
        m_forward = false;
        u32 replaced = 0;
        for (i32 index = count - 1; index >= 0; index--) {
            if (m_matches[index].excluded)
                continue;
            selectFound(index, false);
            m_currentIndex = index;
            replaceNext();
            replaced += 1;
            auto errorCode = static_cast<i32>(findAllMatches());
            if (errorCode <= 0)
                return errorCode;
            restoreExcludedMatches();
        }

        m_lines->addUndo(m_undoRecords);
        m_lines->m_state = state;
        m_forward = forward;
        return replaced;
    }

    char Lines::at(Coordinates position, Line::LinePart part, Lines::LineType type)  {
        if (size() != 0)
            position.m_line = mod(position.m_line, size());
        else
            return '\0';
        if (at(position.m_line).maxColumn() != 0)
            position.m_column = mod(position.m_column, at(position.m_line).maxColumn());
        else
            return '\0';
        if (type == LineType::Unfolded)
            return m_unfoldedLines.at(position.m_line).part(part).at(lineCoordsIndex(position));
        else if (type == LineType::Auto || type == LineType::Folded) {
            auto row = lineIndexToRow(position.m_line);
            if (!m_foldedLines.contains(row) || m_foldedLines.at(row).m_full.m_start.m_line != position.m_line)
                return m_unfoldedLines.at(position.m_line).part(part).at(lineCoordsIndex(position));
            return m_foldedLines.at(row).m_foldedLine.part(part).at(lineCoordsIndex(position));
        }
        return '\0';
    }

    Line &Lines::at(i32 index, Lines::LineType type)  {
        if (size() != 0)
            index = mod(index, size());
        else
            return const_cast<Line &>(s_emptyLine);
        auto row = lineIndexToRow(index);
        if (row < 0 || row > getGlobalRowMax())
            return const_cast<Line &>(s_emptyLine);
        if (type == LineType::Unfolded || !m_foldedLines.contains(row) || m_foldedLines.at(row).m_full.m_start.m_line != index)
            return m_unfoldedLines.at(index);
        return m_foldedLines.at(row).m_foldedLine;
    }

    char Lines::operator[](Coordinates position) {
        if (size() != 0)
            position.m_line = mod(position.m_line, size());
        else
            position.m_line = 0;
        if (at(position.m_line).maxColumn() != 0)
            position.m_column = mod(position.m_column, at(position.m_line).maxColumn() + 1);
        else
            position.m_column = 0;
        return m_unfoldedLines[position.m_line].m_chars[lineCoordsIndex(position)];
    }

     Line &Lines::operator[](i32 index)  {
        if (size() != 0)
            index = mod(index, size());
        else
            index = 0;
        i32 globalRowMax = getGlobalRowMax();
        if (rowToLineIndex(globalRowMax) < size()) {
            m_globalRowMaxChanged = true;
            globalRowMax = getGlobalRowMax();
        }

        i32 row = lineIndexToRow(index);

        if (globalRowMax > 0)
            row = mod(row, globalRowMax + 1);
        else
            row = 0;
        if (!m_foldedLines.contains(row) || m_foldedLines[row].m_full.m_start.m_line != index)
            return m_unfoldedLines.at(index);
        return m_foldedLines[row].m_foldedLine;
    }

    void Lines::setErrorMarkers(TextEditor::ErrorMarkers markers) {
        m_errorMarkers = std::move(markers);
    }

    i32 Lines::size() const {
        return (i32)m_unfoldedLines.size();
    }

      i32 TextEditor::getTotalLines() const {
        return m_lines.size();
    }

    void TextEditor::setBreakpoints(const Breakpoints &markers) {
        m_lines.setBreakpoints(markers);
    }

    void Lines::toggleBreakpoint(i32 lineNumber) {
        lineNumber = mod(lineNumber, size() + 1);
        bool toggle = !m_breakpoints.contains(lineNumber);
        setBreakpoint(lineNumber, toggle);
    }

    void Lines::setBreakpoints(const Breakpoints &breakpoints) {
        m_breakpoints = breakpoints;
    }

    void Lines::setBreakpoint(i32 lineNumber, bool addBreakpoint) {
        lineNumber = mod(lineNumber, size() + 1);
        bool lineHasBreakpoint = m_breakpoints.contains(lineNumber);
        if (addBreakpoint != lineHasBreakpoint)  {
            m_breakPointsChanged = true;
            if (addBreakpoint)
                m_breakpoints.insert(lineNumber);
            else
                m_breakpoints.erase(lineNumber);
        } else
            m_breakPointsChanged = false;
    }

    TextEditor::Breakpoints &Lines::getBreakpoints() {
        return m_breakpoints;
    }

    Coordinates Lines::findCommentEdge(Coordinates position, i8 direction) {
        auto result = Invalid;
        if (direction == 1)
            result = InvalidEndCoordinates;
        auto lineIndex = position.m_line;
        if (lineIndex < 0 || lineIndex >= size())
            return result;
        char ch = at(position,Line::LinePart::Flags);
        i32 lineLength = m_unfoldedLines[lineIndex].size();
        Flags flag(ch);
        if (!flag.m_tabCommentDirectiveFlags.isComment())
            return result;
        i32 i = lineIndex + direction;
        std::string::size_type idx = std::string::npos;
        while (direction * i < (direction + 1) / 2 * size()) {
            std::string line = m_unfoldedLines[i].m_flags;
            lineLength = m_unfoldedLines[i].size();
            if (direction == 1)
                idx = line.find_last_not_of(ch);
            else
                idx = line.find_first_not_of(ch);
            if (idx != std::string::npos)
                break;
            i += direction;
        }
        i = std::clamp(i,0,size() - 1);
        i32 j;
        if (idx == std::string::npos)
            j = 0;
        else
            j = std::clamp((i32)idx - direction, 0, lineLength - 1);
        return {i, j};
    }

    Range Lines::findCommentRange(Coordinates position) {
        auto start = findCommentEdge(position, -1);
        auto end = findCommentEdge(position,  1);
        return {start, end};
    }

    void Lines::validateCodeBlocks() {
        Blocks toDelete;
        for (auto block: m_codeBlocks.m_blocks) {
            if (block == s_globalScope)
                continue;
            bool checkEnd = block.m_end.m_line != s_largestI32;

            if (block.m_start.m_line >= size() || (checkEnd && block.m_end.m_line >= size())) {
                toDelete.insert(block);
                continue;
            }
            auto maxColumnStart = m_unfoldedLines[block.m_start.m_line].maxColumn();
            if (block.m_start.m_column > maxColumnStart || (checkEnd && block.m_end.m_column > m_unfoldedLines[block.m_end.m_line].maxColumn())) {
                toDelete.insert(block);
                continue;
            }
            auto delimiterCoordinates = m_codeBlocks.m_delimiterRanges[block];
            if (delimiterCoordinates.m_start.m_line >= size() || (checkEnd && delimiterCoordinates.m_end.m_line >= size())) {
                toDelete.insert(block);
                continue;
            }
            maxColumnStart = m_unfoldedLines[delimiterCoordinates.m_start.m_line].maxColumn();
            i32 delimiterEndLineIndex = mod(delimiterCoordinates.m_end.m_line, size());
            if (delimiterCoordinates.m_start.m_column > maxColumnStart || (checkEnd && delimiterCoordinates.m_end.m_column > m_unfoldedLines[delimiterEndLineIndex].maxColumn())) {
                toDelete.insert(block);
                continue;
            }
        }
        for (auto block: toDelete)
            m_codeBlocks.remove(block);
    }

    void Lines::colorizeLines(i32 startLine, i32 endLine) {
        startLine = mod(startLine, size());
        endLine = mod(endLine, size());
        for (i32 i = startLine; i <= endLine; i++)
            m_unfoldedLines[i].m_colorized = false;
    }

    bool Lines::wasLineMoved(i32 lineIndex) {
        if (!Interval(0, size() - 1).contains(lineIndex))
            return false;

        return m_unfoldedLines[lineIndex].m_lineIndex != lineIndex;
    }

    i32 Lines::recurse(i32 firstNotMoved, i32 lastMoved) {
        if (lastMoved - firstNotMoved <= 1)
            return lastMoved;
        auto mid = (firstNotMoved + lastMoved) / 2;
        if (wasLineMoved(mid))
            return recurse(firstNotMoved, mid);
        else
            return recurse(mid, lastMoved);
    }

    i32 Lines::firstMovedLineIndex() {
        if (!wasLineMoved(size() - 1))
            return -1;
        if (wasLineMoved(0))
            return 0;
        auto lastMoved = size() - 1;
        auto firstNotMoved = 0;
        return recurse(firstNotMoved, lastMoved);
    }

    void Lines::resetMovedLines(i32 lineIndex) {
        if (lineIndex < 0 || lineIndex >= size())
            return;
        while (lineIndex < size()) {
            m_unfoldedLines[lineIndex].m_lineIndex = lineIndex;
            lineIndex++;
        }
    }

    void TextEditor::reset()  {
        m_lines.m_unfoldedLines.resize(1);
        m_lines.m_unfoldedLines[0].clear();
        setCursorPosition({0,0});
        m_lines.m_state.m_selection = Range({0,0},{0,0});
        m_lines.m_state.m_cursorPosition = {0,0};
        m_lines.m_codeBlocks.clear();
        m_lines.m_errorMarkers.clear();
        m_lines.m_breakpoints.clear();
        m_lines.m_foldedLines.clear();
        m_lines.m_textChanged = false;
        m_lines.m_globalRowMaxChanged = false;
        m_lines.m_leadingLineSpaces.clear();
        m_lines.m_lineIndentation.clear();
    }

    void Lines::replaceTabsWithSpaces(i32 lineIndex) {
        lineIndex = mod(lineIndex, size());
        auto &line = m_unfoldedLines[lineIndex];
        auto idx = line.m_chars.find('\t');
        while (idx != std::string::npos) {
            line.erase(line.begin() + idx);
            auto spacesToInsert = m_tabSize - (idx % m_tabSize);
            std::string spaces(spacesToInsert, ' ');
            if (!m_useSpacesForTabs) {
                std::string flags = std::string(spacesToInsert, std::to_underlying(Line::TabCommentDirectiveValues::TabFiller));
                flags[0] -= 1;
                Line spacesLine(spaces, std::string(spacesToInsert, 0), flags);
                line.insert(line.begin() + idx, spacesLine.begin(), spacesLine.end());
            } else
                line.insert(line.begin() + idx, spaces.begin(), spaces.end());
            idx = line.m_chars.find('\t', idx + spacesToInsert);
        }
    }

    std::string Line::replaceSpacesWithTabs() const {
        std::string result = m_chars;
        std::string flags = m_flags;
        auto idx = flags.find(std::to_underlying(Line::TabCommentDirectiveValues::TabStart));
        while (idx != std::string::npos) {
            auto idx2 = flags.find_first_not_of(std::to_underlying(Line::TabCommentDirectiveValues::TabFiller), idx + 1);
            if (idx2 == std::string::npos)
                idx2 = flags.size();
            auto tabSize = idx2 - idx;
            result.replace(idx, tabSize, "\t");
            flags.replace(idx, tabSize, std::to_string(std::to_underlying(Line::TabCommentDirectiveValues::TabStart)));
            idx = flags.find(std::to_underlying(Line::TabCommentDirectiveValues::TabStart), idx + 1);
        }
        return result;
    }

    std::string Lines::replaceSpacesWithTabs(i32 lineIndex) {
        lineIndex = mod(lineIndex, size());
        auto &line = m_unfoldedLines[lineIndex];
        return line.replaceSpacesWithTabs();
    }

    std::string Lines::preprocessText(const std::string &code) {
        std::string result = wolv::util::replaceStrings(code, "\r\n", "\n");
        result = wolv::util::replaceStrings(result, "\r", "\n");

        return result;
    }

    void TextEditor::useSpacesForIndentation() {
        m_tabSize = m_lines.m_tabSize;
        m_lines.useSpacesForIndentation();
    }

    void Lines::useSpacesForIndentation() {
        for (u32 i = 0; i < m_leadingLineSpaces.size(); i++) {
            if (m_leadingLineSpaces[i] >= m_tabSize) {
                auto &line = m_unfoldedLines[i];
                i32 spacesToReplace = m_leadingLineSpaces[i] / m_tabSize * m_tabSize;
                line.m_flags.replace(0, spacesToReplace, std::string(spacesToReplace, 0));
            }
        }
    }

    void TextEditor::useTabsForIndentation() {
        m_tabSize = m_lines.m_tabSize;
        m_lines.useTabsForIndentation();
    }

    void Lines::useTabsForIndentation() {
        std::string tabFlags = std::string(m_tabSize, std::to_underlying(Line::TabCommentDirectiveValues::TabFiller));
        tabFlags[0] -= 1;
        for (u32 i = 0; i < m_leadingLineSpaces.size(); i++) {
            if (m_leadingLineSpaces[i] >= m_tabSize) {
                auto &line = m_unfoldedLines[i];
                i32 spacesToReplace = m_leadingLineSpaces[i] / m_tabSize;
                for (i32 j = 0; j < spacesToReplace; j++) {
                    line.m_flags.replace(j * m_tabSize, m_tabSize, tabFlags);
                }
            }
        }
    }
}