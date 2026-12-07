#include <ui/text_editor.hpp>
#include <hex/helpers/scaling.hpp>
#include <wolv/utils/string.hpp>
#ifndef IMHEX_TESTS
#include <fonts/fonts.hpp>
#endif
#include <algorithm>
#include <numeric>

namespace hex::ui {


    using Coordinates   = TextEditor::Coordinates;
    using Segments      = TextEditor::Segments;
    using Line          = TextEditor::Line;
    using Lines         = TextEditor::Lines;

    Line Line::trim(TrimMode trimMode) {
        if (m_chars.empty())
            return s_emptyLine;
        std::string trimmed = wolv::util::trim(m_chars);
        auto idx = m_chars.find(trimmed);
        if (idx == std::string::npos)
            return s_emptyLine;
        if (trimMode == TrimMode::TrimNone)
            return *this;
        else if (trimMode == TrimMode::TrimEnd)
            return subLine(0, idx + trimmed.size());
        else if (trimMode == TrimMode::TrimStart)
            return subLine(idx, size() - idx);
        else
            return subLine(idx, trimmed.size());
    }

    i32 Line::columnIndex(i32 lineColumn) const {
        return TextEditor::stringByteCount(m_chars, lineColumn);
    }

    i32 Line::indexColumn(i32 stringIndex) const {
        return TextEditor::stringCharacterCount(m_chars, stringIndex);
    }

    i32 Line::leadingSpacesCount(i32 index) {
        if (!size() || (Flags(m_flags[0]).m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::DirectiveDeactivated))
            return 0;
        return TextEditor::stringLeadingSpacesCount(m_chars, index);
    }

    i32 TextEditor::stringByteCount(const std::string_view &str, i32 lineColumn) {
        if (lineColumn < 0)
            return str.size();
        i32 limit = str.size();
        if (!limit || !lineColumn) return 0;

        i32 lastNewLine = 0;
        i32 index;
        i32 count;
        for (index = 0, count = 0; index < limit && count < lineColumn; count++) {
            auto ch = str[index];
            index += TextEditor::utf8CharLength(ch);
            if (ch == '\n')
                lastNewLine = index;
            if (ch == '\t')
                count += (m_tabSize - ((index - lastNewLine) % m_tabSize));
        }

        return index;
    }

    i32 TextEditor::stringCharacterCount(const std::string_view &str, i32 stringIndex) {
        i32 limit;
        if (stringIndex < 0)
            limit = str.size();
        else
            limit = std::min(stringIndex, (i32) str.size());

        limit = std::max(0, limit);
        if (!limit) return 0;

        i32 lastNewLine = 0;
        i32 index;
        i32 count;
        for (index = 0, count = 0; index < limit; count++) {
            auto ch = str[index];
            index += TextEditor::utf8CharLength(ch);
            if (ch == '\n')
                lastNewLine = index;
            if (ch == '\t')
                count += (m_tabSize - ((index - lastNewLine) % m_tabSize));
        }

        return count;
    }

    i32 TextEditor::stringLeadingSpacesCount(const std::string_view &str, i32 stringIndex) {
        auto idx = str.find_first_not_of(' ',stringIndex);
        if (idx == std::string::npos)
            return str.size() - stringIndex;
        return idx - stringIndex;
    }

    i32 Line::maxColumn() {
        if (m_lineMaxColumn > 0 && m_lineMaxColumn <= (i32) size())
            return m_lineMaxColumn;
        m_lineMaxColumn = indexColumn((i32) size());
        return m_lineMaxColumn;
    }

    i32 Line::maxColumn() const {
        if (m_lineMaxColumn > 0 && m_lineMaxColumn <= (i32) size())
            return m_lineMaxColumn;
        return indexColumn((i32) size());
    }

    i32 Line::stringTextSize(const std::string &str) const {
        if (str.empty())
            return 0;
        if (ImGui::GetFont() == nullptr) {
#ifndef IMHEX_TESTS
            fonts::CodeEditor().push();
            i32 result =  ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, str.c_str(), nullptr, nullptr).x;
            fonts::CodeEditor().pop();
            return result;
#else
            return 0;
#endif
        }
        return ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, str.c_str(), nullptr, nullptr).x;
    }

    i32 Line::textSize(u32 index) const {
        if (m_chars.empty())
            return 0;
        return stringTextSize(m_chars.substr(0, index));
    }

    i32 Line::textSize() const {
        if (m_chars.empty())
            return 0;
        return stringTextSize(m_chars);
    }

    i32 Line::lineTextSize(TrimMode trimMode) {
        auto trimmedLine = trim(trimMode);
        return trimmedLine.textSize();
    }

    i32 Line::textSizeIndex(float textSize, i32 position) {
        i32 result = textSize /  ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, "#", nullptr, nullptr).x;
        auto currentSize = stringTextSize(m_chars.substr(position, result));
        while (currentSize < textSize && (u32)(position + result) < size()) {
            result += TextEditor::utf8CharLength(m_chars[position + result]);
            currentSize = stringTextSize(m_chars.substr(position, result));
        }
        return result;
    }

    // https://en.wikipedia.org/wiki/UTF-8
// We assume that the char is a standalone character (<128) or a leading byte of an UTF-8 code sequence (non-10xxxxxx code)
    i32 TextEditor::utf8CharLength(u8 c) {
        if ((c & 0xFE) == 0xFC)
            return 6;
        if ((c & 0xFC) == 0xF8)
            return 5;
        if ((c & 0xF8) == 0xF0)
            return 4;
        if ((c & 0xF0) == 0xE0)
            return 3;
        if ((c & 0xE0) == 0xC0)
            return 2;
        return 1;
    }

    i32 Lines::lineMaxColumn(i32 lineIndex) {
        if (lineIndex >= (i64) size() || lineIndex < 0)
            return 0;

        return (*this)[lineIndex].maxColumn();
    }

    // "Borrowed" from ImGui source
    void TextEditor::imTextCharToUtf8(std::string &buffer, u32 c) {
        if (c < 0x80) {
            buffer += (char) c;
            return;
        }
        if (c < 0x800) {
            buffer += (char) (0xc0 + (c >> 6));
            buffer += (char) (0x80 + (c & 0x3f));
            return;
        }
        if (c >= 0xdc00 && c < 0xe000)
            return;
        if (c >= 0xd800 && c < 0xdc00) {
            buffer += (char) (0xf0 + (c >> 18));
            buffer += (char) (0x80 + ((c >> 12) & 0x3f));
            buffer += (char) (0x80 + ((c >> 6) & 0x3f));
            buffer += (char) (0x80 + ((c) & 0x3f));
            return;
        }
        // else if (c < 0x10000)
        {
            buffer += (char) (0xe0 + (c >> 12));
            buffer += (char) (0x80 + ((c >> 6) & 0x3f));
            buffer += (char) (0x80 + ((c) & 0x3f));
            return;
        }
    }

    i32 TextEditor::imTextCharToUtf8(char *buffer, i32 buf_size, u32 c) {
        std::string input;
        imTextCharToUtf8(input, c);
        auto size = std::min((i32)input.size(),buf_size - 1);
        i32 i = 0;
        for (; i < size; i++)
            buffer[i] = input[i];
        buffer[i] = 0;
        return size;
    }

    Coordinates TextEditor::screenPosCoordinates(const ImVec2 &position) {
        auto boxSize = m_lines.m_charAdvance.x + (((u32)m_lines.m_charAdvance.x % 2) ? 4.0f : 3.0f);
        if (m_lines.isEmpty())
            return lineCoordinates(0, 0);
        auto lineSize = m_lines.size();
        if (position.y > m_lines.getLineStartScreenPos(0, lineIndexToRow(lineSize - 1)).y + m_lines.m_charAdvance.y)
            return lineCoordinates(-1, -1);

        auto local = position - m_lines.m_cursorScreenPosition;
        auto row = screenPosToRow(position);
        auto scrollX = ImGui::GetScrollX();
        auto scrollY = ImGui::GetScrollY();
        Coordinates result = Coordinates(0, 0);
        i32 lineIndex= rowToLineIndex((i32) std::floor(row));

        if ((local.y > ImGui::GetWindowHeight() + scrollY - (m_scrollX ? ImGui::GetStyle().ScrollbarSize : 0))) {
            return Invalid;
        }
        if (local.y < 0)
            return result;

        if (lineIndex < 0 ||  lineIndex >= m_lines.size())
            return Invalid;


        result.m_line = lineIndex;
        if (m_lines.m_codeBlocks.m_startsLineMap.contains(lineIndex) || m_lines.m_codeBlocks.m_endsLineMap.contains(lineIndex)) {
            if (local.x < (boxSize - 1)/2)
                return Invalid;

        } else if (local.x < 0 || m_lines[lineIndex].empty())
            return {lineIndex, 0};

        auto &line = m_lines[result.m_line].m_chars;
        i32 count = 0;
        u64 length;
        i32 increase;
        do {
            increase = TextEditor::utf8CharLength(line[count]);
            count += increase;
            std::string partialLine = line.substr(0, count);
            length = ImGui::CalcTextSize(partialLine.c_str(), nullptr, false, 0).x;
        } while (length < local.x && count < (i32) line.size() + increase);

        result = m_lines.lineIndexCoords(lineIndex + 1, count - increase);
        result = m_lines.foldedToUnfoldedCoords(result);
        if (result == Invalid)
            return Invalid;

        auto maxX = ImGui::GetWindowWidth() + scrollX - (m_scrollY ? ImGui::GetStyle().ScrollbarSize : 0);
        if (local.x > maxX)
            return Invalid;

        return m_lines.avoidTabFiller(result);
    }

    Coordinates Lines::avoidTabFiller(const Coordinates &from) {
        auto colIndex = lineCoordsIndex(from);
        auto &lineFlags = m_unfoldedLines[from.m_line].m_flags;
        Coordinates result = from;
        if (!m_useSpacesForTabs && Flags(lineFlags[colIndex]).m_tabCommentDirectiveFlags.isTabCont()) {
            if (colIndex == lineMaxColumn(from.m_line) || !Flags(lineFlags[colIndex + 1]).m_tabCommentDirectiveFlags.isTabCont())
                result.m_column += 1;
            else {
                auto idx = lineFlags.rfind(std::to_underlying(TabCommentDirectiveValues::TabStart), colIndex);
                if (idx != std::string::npos)
                    result.m_column = idx;
            }
        }
        return result;
    }

    Coordinates TextEditor::lineCoordsToIndexCoords(const Coordinates &coordinates) {
        if (coordinates.m_line >= (i64) m_lines.size())
            return Invalid;

        const auto &line = m_lines[coordinates.m_line];
        return {coordinates.m_line,line.columnIndex(coordinates.m_column)};
    }

    i32 Lines::lineCoordsIndex(const Coordinates &coordinates)  {
        if (coordinates.m_line >= (i64) size())
            return -1;

        auto &line = (*this)[coordinates.m_line];
        return line.columnIndex(coordinates.m_column);
    }

    Coordinates Lines::lineIndexCoords(i32 lineNumber, i32 stringIndex) {
        if (lineNumber < 1 || lineNumber > size())
            return lineCoordinates( 0, 0);
        auto &line = (*this)[lineNumber - 1];
        return lineCoordinates(lineNumber - 1, line.indexColumn(stringIndex));
    }

    Coordinates TextEditor::nextCoordinate(TextEditor::Coordinates coordinate) {
        auto result = Coordinates(coordinate.m_line,0);
        if (m_lines.m_unfoldedLines[coordinate.m_line].isEndOfLine(coordinate.m_column))
            result.m_line += 1;
        else
            result.m_column += coordinate.m_column + 1;
        return result;
    }

 /*   bool TextEditor::testFoldMaps(Range toTest) {
        bool result = true;

        for (auto data = toTest.getStart(); data <= toTest.getEnd(); data = nextCoordinate(data)) {
            auto folded = m_lines.unfoldedToFoldedCoords(data);
            auto unfolded = m_lines.foldedToUnfoldedCoords(folded);

            if(data != unfolded) {
                log::info("test failed at: data = {} {}, folded = {} {}, unfolded = {} {}", data.m_line, data.m_column, folded.m_line, folded.m_column, unfolded.m_line, unfolded.m_column);
                result = false;
            }
        }
        return result;
    }*/

    Coordinates Lines::stringIndexCoords(i32 strIndex, const std::string &input) {
        if (strIndex < 0 || strIndex > (i32) input.size())
            return  {0, 0};
        std::string str = input.substr(0, strIndex);
        i32 line = std::count(str.begin(), str.end(), '\n');
        auto index = str.find_last_of('\n');
        str = str.substr(index + 1);
        auto col = stringCharacterCount(str);

        return {line, col};
    }

    i32 Lines::stringCoordsIndex(const Coordinates &coords, const std::string &input) {
        i32 result = 0;
        StringVector lines = wolv::util::splitString(input, "\n", true);
        if (coords.m_line < 0 || coords.m_line >= (i32) lines.size())
            return -1;
        for (i32 lineIndex = 0; lineIndex < coords.m_line; lineIndex++)
            result += lines[lineIndex].size() + 1;

        result += stringByteCount(lines[coords.m_line], coords.m_column);
        return result;
    }

    Coordinates Lines::sourceIndexCoords(i32 strIndex) {
        std::string input = getText();
        return stringIndexCoords(strIndex, input);
    }

    TextEditor::Range Lines::selectionIndexCoords(i32 startIndex, i32 size) {
        std::string input = getText(Line::LinePart::TabbedChars);
        if (startIndex < 0 || (startIndex + size) > (i32) input.size())
            return {lineCoordinates( 0, 0), lineCoordinates( 0, 0)};
        std::string str = input.substr(0, startIndex);
        std::string str2 = input.substr(startIndex, size);
        auto line = std::count(str.begin(), str.end(), '\n');
        auto index = str.find_last_of('\n');
        str = str.substr(index + 1);
        auto col = stringCharacterCount(str);
        auto start = lineCoordinates(line, col);
        auto addedLines = std::count(str2.begin(), str2.end(), '\n');
        if (addedLines > 0) {
            index = str2.find_last_of('\n');
            str2 = str2.substr(index + 1);
            col = stringCharacterCount(str2);
            return {start, lineCoordinates(line + addedLines, col)};
        } else {
            col += stringCharacterCount(str2);
            return {start, lineCoordinates(line, col)};
        }
    }

    i32 Lines::sourceCoordsIndex(const Coordinates &coordinates) {
        //std::string input = getText();
        i32 result = 0;
        if (coordinates.m_line < 0 || coordinates.m_line >= size())
            return 0;
        if (coordinates.m_line > 0) {
            result = std::accumulate(
                    m_unfoldedLines.begin(), m_unfoldedLines.begin() + coordinates.m_line, 0,
                    [](int sum, const Line &line) {
                        return sum + line.size(Line::LinePart::TabbedChars) + 1;
                    }
            );
        }
        result += lineCoordsIndex(coordinates);
        return result;
    }

    Segments Lines::unfoldedEllipsisCoordinates(Range unfoldedSegment, Range blockCoordinates) {

        auto lineStart = m_unfoldedLines[unfoldedSegment.m_start.m_line];
        float unfoldedSpan1, unfoldedSpan2, unfoldedSpan3;
        float unprocessedSpan1 = 0, unprocessedSpan2 = 0, unprocessedSpan3 = 0;
        bool addsBothEnds = true;
        if (unfoldedSegment.isSingleLine()) {
            unprocessedSpan1 = unfoldedSpan1 = unfoldedSegment.m_end.m_column - unfoldedSegment.m_start.m_column - 1;
            unprocessedSpan3 = unfoldedSpan3 = 0.0f;
            unprocessedSpan2 = unfoldedSpan2 = 0.0f;
        } else if (m_codeBlocks.m_actionable.contains(blockCoordinates) && !m_codeBlocks.m_actionable[blockCoordinates]) {
            addsBothEnds = false;
            unfoldedSpan1 = std::max(m_unfoldedLines[unfoldedSegment.m_start.m_line].maxColumn(), 0);
            unfoldedSpan3 = std::max(m_unfoldedLines[unfoldedSegment.m_end.m_line].maxColumn(), 0);
            unfoldedSpan2 = 0;
            for (i32 j = unfoldedSegment.m_start.m_line + 1; j < unfoldedSegment.m_end.m_line; j++)
                unfoldedSpan2 += m_unfoldedLines[j].maxColumn();

        } else {
            unprocessedSpan1 = unfoldedSpan1 = std::max(lineStart.maxColumn() - unfoldedSegment.m_start.m_column - 1, 0);
            unprocessedSpan3 = unfoldedSpan3 = std::max(unfoldedSegment.m_end.m_column - 2, 0);
            unfoldedSpan2 = 0;
            for (i32 j = unfoldedSegment.m_start.m_line + 1; j < unfoldedSegment.m_end.m_line; j++)
                unfoldedSpan2 += m_unfoldedLines[j].maxColumn();

            unprocessedSpan2 = unfoldedSpan2;
        }

        auto totalUnfoldedSpan = unfoldedSpan1 + unfoldedSpan2 + unfoldedSpan3;
        Segments unfoldedEllipsisCoordinates(4);
        unfoldedEllipsisCoordinates[0] = unfoldedSegment.m_start + Coordinates(0, 1);
        unfoldedEllipsisCoordinates[3] = unfoldedSegment.m_end;
        if (totalUnfoldedSpan < 3.0f) {
            unfoldedEllipsisCoordinates[1] =  unfoldedEllipsisCoordinates[3];
            unfoldedEllipsisCoordinates[2] = unfoldedEllipsisCoordinates[0];

            return unfoldedEllipsisCoordinates;
        }

        float spanFragment = totalUnfoldedSpan / 3.0f;

        if (!addsBothEnds) {
            auto line = lineStart;
            u32 currentIndex = 0;
            while (currentIndex < 2) {
                if (line.maxColumn() == unfoldedEllipsisCoordinates[currentIndex].m_column) {
                    auto nextLine = unfoldedEllipsisCoordinates[currentIndex].m_line + 1;
                    if (nextLine == unfoldedSegment.m_end.m_line)
                        break;
                    unfoldedEllipsisCoordinates[currentIndex + 1] = Coordinates(nextLine, 0);
                    line = m_unfoldedLines[nextLine];
                } else {
                    unfoldedEllipsisCoordinates[currentIndex + 1] = unfoldedEllipsisCoordinates[currentIndex] + Coordinates(0, 1);
                }
                currentIndex++;
            }
        } else {

            i32 i = 1;
            while ((unprocessedSpan1 > spanFragment || std::fabs(unprocessedSpan1 - spanFragment) < 0.001) && i < 3) {
                unfoldedEllipsisCoordinates[i] = lineCoordinates(unfoldedEllipsisCoordinates[1].m_line, 1 + unfoldedEllipsisCoordinates[1].m_column + std::round(i * spanFragment));
                unprocessedSpan1 -= spanFragment;
                i++;
            }
            auto leftOver = unprocessedSpan1;
            unprocessedSpan2 += leftOver;
            if ((unprocessedSpan2 > spanFragment || std::fabs(unprocessedSpan2 - spanFragment) < 0.001) && i < 3) {
                float lineLength = 0.0f;
                for (i32 j = unfoldedSegment.m_start.m_line + 1; j < unfoldedSegment.m_end.m_line; j++) {
                    auto currentLineLength = (float) m_unfoldedLines[j].maxColumn();
                    lineLength += currentLineLength + leftOver;
                    leftOver = 0.0f;
                    while ((lineLength > spanFragment || std::fabs(lineLength - spanFragment) < 0.001) && i < 3) {
                        unfoldedEllipsisCoordinates[i] = lineCoordinates(j, std::round(currentLineLength - lineLength + spanFragment));
                        unprocessedSpan2 -= spanFragment;
                        lineLength -= spanFragment;
                        i++;
                    }
                }
            }
            unprocessedSpan3 += unprocessedSpan2;
            leftOver = unprocessedSpan2;
            auto firstI = i;
            while ((unprocessedSpan3 >= spanFragment || std::fabs(unprocessedSpan3 - spanFragment) < 0.001) && i < 3) {
                unfoldedEllipsisCoordinates[i] = lineCoordinates(unfoldedEllipsisCoordinates[3].m_line, std::round((i - firstI + 1) * (spanFragment - leftOver)));
                unprocessedSpan3 -= spanFragment;
                i++;
            }
        }

        if (unfoldedEllipsisCoordinates[1] <= unfoldedEllipsisCoordinates[0] || unfoldedEllipsisCoordinates[2] <= unfoldedEllipsisCoordinates[1]) {
            unfoldedEllipsisCoordinates[1] = unfoldedEllipsisCoordinates[3];
            unfoldedEllipsisCoordinates[2] = unfoldedEllipsisCoordinates[0];
        }

        return unfoldedEllipsisCoordinates;
    }

    Coordinates Lines::foldedToUnfoldedCoords(const Coordinates &coords) {
        auto lineCoords = lineCoordinates(coords);
        auto row = lineIndexToRow(lineCoords.m_line);
        if (row == -1.0 || !m_foldedLines.contains(row))
            return coords;
        FoldedLine foldedLine = m_foldedLines[row];
        auto foldedSegments = foldedLine.m_foldedSegments;
        auto unfoldedSegments = foldedLine.m_unfoldedSegments;
        u32 idx;
        auto blocksSize = foldedLine.m_blocks.size();
        if (blocksSize == 0)
            return coords;
        Range unfoldedSegmentRange;
        Range unfoldedRange;
        Range foldedRange;
        Include endsInclusive = Include::Both;
        for (idx = 0; idx <= 2 * blocksSize; idx++) {
            foldedRange = Range(foldedSegments[idx], foldedSegments[idx + 1]);
            unfoldedRange = Range(unfoldedSegments[idx], unfoldedSegments[idx + 1]);
            if (foldedRange.contains(lineCoords, endsInclusive)) {
                auto firstIdx = idx;
                if (idx == 2 * blocksSize)
                    firstIdx = idx - 1;
                else if (idx % 2 == 0)
                    firstIdx = idx + 1;
                unfoldedSegmentRange = Range(unfoldedSegments[firstIdx], unfoldedSegments[firstIdx + 1]);
                break;
            }
            endsInclusive = Include::End;
        }
        if (idx > 2 * blocksSize)
            return coords;

        if (idx % 2) {
            Segments unfoldedEllipsisCoordinates = this->unfoldedEllipsisCoordinates(unfoldedSegmentRange, foldedLine.m_blocks[idx >> 1]);

            idx = idx >> 1;
            if (idx >= foldedLine.m_ellipsisIndices.size())
                return coords;
            auto ellipsisColumn = foldedLine.m_ellipsisIndices[idx];
            i32 index = std::clamp(lineCoords.m_column - ellipsisColumn, 0, (i32) unfoldedEllipsisCoordinates.size() - 1);

            return unfoldedEllipsisCoordinates[index];
        } else if (lineCoords == foldedRange.m_end)
            return unfoldedRange.m_end;
        return lineCoordinates(unfoldedRange.m_start.m_line, lineCoords.m_column - (foldedRange.m_start.m_column) + unfoldedRange.m_start.m_column);
     }

    Coordinates Lines::unfoldedToFoldedCoords(const Coordinates &coords) {
        auto lineCoords = lineCoordinates(coords);
        auto row = lineIndexToRow(lineCoords.m_line);
        Coordinates result;
        if (row == -1 || !m_foldedLines.contains(row))
            return coords;

        FoldedLine foldedLine = m_foldedLines[row];
        auto foldedSegments = foldedLine.m_foldedSegments;
        auto unfoldedSegments = foldedLine.m_unfoldedSegments;
        result.m_line = foldedLine.m_full.m_start.m_line;
        u32 idx;
        auto blocksSize = foldedLine.m_blocks.size();

        if (blocksSize == 0)
            return coords;
        Range unfoldedSegmentRange;
        Range unfoldedRange;
        Range foldedRange;
        Include endsInclusive = Include::Both;
        for (idx = 0; idx <= 2 * blocksSize; idx++) {
            unfoldedRange = Range(unfoldedSegments[idx], unfoldedSegments[idx + 1]);
            foldedRange = Range(foldedSegments[idx], foldedSegments[idx + 1]);

            if (unfoldedRange.contains(lineCoords, endsInclusive)) {
                auto firstIdx = idx;
                if (idx == 2 * blocksSize)
                    firstIdx = idx - 1;
                else if (idx % 2 == 0)
                    firstIdx = idx + 1;
                unfoldedSegmentRange = Range(unfoldedSegments[firstIdx], unfoldedSegments[firstIdx + 1]);
                break;
            }
            endsInclusive = Include::End;
        }
        if (idx > 2 * blocksSize)
            return coords;

        if (idx % 2) {
            result.m_column = foldedLine.m_ellipsisIndices[idx / 2];
            Segments unfoldedEllipsisCoordinates = this->unfoldedEllipsisCoordinates(unfoldedSegmentRange, foldedLine.m_blocks[idx / 2]);

            if (!Range(unfoldedEllipsisCoordinates[0], unfoldedEllipsisCoordinates[1]).contains(lineCoords, Include::Start)) {

                if (unfoldedEllipsisCoordinates[2] > unfoldedEllipsisCoordinates[1]) {
                    if (Range(unfoldedEllipsisCoordinates[1], unfoldedEllipsisCoordinates[2]).contains(lineCoords, Include::Start))
                        result.m_column += 1;
                    else if (Range(unfoldedEllipsisCoordinates[2], unfoldedEllipsisCoordinates[3]).contains(lineCoords, Include::Start))
                        result.m_column += 2;
                }
                if (lineCoords >= unfoldedEllipsisCoordinates[3])
                    result.m_column += 3;
            }
        } else {
            if (lineCoords == unfoldedRange.m_end)
                result = foldedRange.m_end;
            else
                result.m_column = lineCoords.m_column - unfoldedRange.m_start.m_column + foldedRange.m_start.m_column;
        }
        return result;
    }
}
