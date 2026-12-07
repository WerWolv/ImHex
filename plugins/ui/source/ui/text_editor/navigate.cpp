#include "imgui.h"
#include <ui/text_editor.hpp>
#include <algorithm>


namespace hex::ui {
    using Coordinates       = TextEditor::Coordinates;
    using Range             = TextEditor::Range;
    using Line              = TextEditor::Line;
    using Lines             = TextEditor::Lines;
    using MatchedDelimiter  = TextEditor::MatchedDelimiter;
    using Direction         = MatchedDelimiter::Direction;


    static bool isWordChar(char c) {
        auto asUChar = static_cast<u8>(c);
        return std::isalnum(asUChar) || c == '_' || asUChar > 0x7F;
    }


    void TextEditor::jumpToLine(i32 line) {
        auto newPos = m_lines.m_state.m_cursorPosition;
        if (line != -1) {
            newPos = m_lines.lineCoordinates(line, 0);
        }
        jumpToCoords(newPos);
    }

    void TextEditor::jumpToCoords(const Coordinates &coords) {
        setSelection(Range(coords, coords));
        m_lines.setCursorPosition(coords, true);
        m_lines.ensureCursorVisible();

        m_lines.setFocusAtCoords(coords, true);
    }

    void TextEditor::moveToMatchedDelimiter(bool select) {
        m_lines.moveToMatchedDelimiter(select);
    }

    Coordinates Lines::rfind( const std::string &text, const Coordinates &from, Line::LinePart part) {
        Coordinates result = Invalid;
        if (text.empty() || isEmpty() || from.m_line >= size() || from.m_line < 0)
            return result;
        for (i32 i = from.m_line; i >= 0; --i) {
            auto &line = m_unfoldedLines[i];
            auto index = line.part(part).rfind(text, (i == from.m_line) ? from.m_column : std::string::npos);
            if (index != std::string::npos) {
                result = Coordinates( i, line.indexColumn(index));
                break;
            }
        }
        return result;
    }

    Coordinates Lines::find_last_of( const std::string &text, const Coordinates &from, Line::LinePart part) {
        Coordinates result = Invalid;
        if (text.empty() || isEmpty() || from.m_line >= size() || from.m_line < 0)
            return result;
        for (i32 i = from.m_line; i >= 0; --i) {
            auto &line = m_unfoldedLines[i];
            auto index = line.part(part).find_last_of(text, (i == from.m_line) ? from.m_column : std::string::npos);
            if (index != std::string::npos) {
                result = Coordinates( i, line.indexColumn(index));
                break;
            }
        }
        return result;
    }

    Coordinates Lines::find(const std::string &text, const Coordinates &from, Line::LinePart part) {
        Coordinates result = Invalid;
        if (text.empty() || isEmpty() || from.m_line >= size() || from.m_line < 0)
            return result;
        for (i32 i = from.m_line; i < size(); ++i) {
            auto &line = m_unfoldedLines[i];
            auto index = line.part(part).find(text, (i == from.m_line) ? from.m_column : 0);
            if (index != std::string::npos) {
                result = Coordinates( i, line.indexColumn(index));
                break;
            }
        }

        return result;
    }

    Coordinates Lines::find_first_of(const std::string &text, const Coordinates &from, Line::LinePart part) {
        Coordinates result = Invalid;
        if (text.empty() || isEmpty() || from.m_line >= size() || from.m_line < 0)
            return result;
        for (i32 i = from.m_line; i < size(); ++i) {
            auto &line = m_unfoldedLines[i];
            auto index = line.part(part).find_first_of(text, (i == from.m_line) ? from.m_column : 0);
            if (index != std::string::npos) {
                result = Coordinates( i, line.indexColumn(index));
                break;
            }
        }

        return result;
    }

    void Lines::resetInteractiveSelection() {
        m_interactiveSelection.m_start = m_interactiveSelection.m_end = m_state.m_cursorPosition;
    }

    void Lines::resetSelection() {
        m_state.m_selection.m_start = m_state.m_selection.m_end = m_state.m_cursorPosition;
    }


    void Lines::selectUsingStart(bool select, const Coordinates &oldPos) {
        if (select) {
            if (oldPos == m_interactiveSelection.m_end)
                m_interactiveSelection.m_end = m_state.m_cursorPosition;
            else if (oldPos == m_interactiveSelection.m_start)
                m_interactiveSelection.m_start = m_state.m_cursorPosition;
            else {
                m_interactiveSelection.m_start = oldPos;
                m_interactiveSelection.m_end = m_state.m_cursorPosition;
            }
        } else
            resetInteractiveSelection();
    }


    void Lines::selectUsingEnd(bool select, const Coordinates &oldPos) {
        if (select) {
            if (oldPos == m_interactiveSelection.m_start)
                m_interactiveSelection.m_start = m_state.m_cursorPosition;
            else if (oldPos == m_interactiveSelection.m_end)
                m_interactiveSelection.m_end = m_state.m_cursorPosition;
            else {
                m_interactiveSelection.m_start = m_state.m_cursorPosition;
                m_interactiveSelection.m_end = oldPos;
            }
        } else
            resetInteractiveSelection();
    }

    void Lines::moveToMatchedDelimiter(bool select) {
        resetCursorBlinkTime();
        if (m_matchedDelimiter.cursorNearDelimiter(this)) {
            auto oldPos = m_matchedDelimiter.m_nearCursor;
            auto colIndex = lineCoordsIndex(oldPos);
            Flags flags((*this)[oldPos.m_line].m_flags[colIndex]);
            if (flags.m_delimiterFlags.isDelimiter()) {
                m_matchedDelimiter.findMatchingDelimiter(this);
                auto newPos = m_matchedDelimiter.m_matched;
                if (newPos != Invalid) {
                    if (select) {
                        if (oldPos == m_interactiveSelection.m_start)
                            m_interactiveSelection.m_start = newPos;
                        else if (oldPos == m_interactiveSelection.m_end)
                            m_interactiveSelection.m_end = newPos;
                        else {
                            m_interactiveSelection = Range(newPos, oldPos);
                        }
                    } else
                        m_interactiveSelection.m_start = m_interactiveSelection.m_end = newPos;

                    setSelection(m_interactiveSelection);
                    setCursorPosition(newPos);
                    ensureCursorVisible();
                }
            }
        }
    }

    void TextEditor::moveUp(i32 amount, bool select) {
        m_lines.resetCursorBlinkTime();
        m_lines.moveUp(amount, select);
        setSelection(m_lines.m_interactiveSelection);
        m_lines.ensureCursorVisible();
    }

    void Lines::moveUp(i32 amount, bool select) {
        auto oldPos = m_state.m_cursorPosition;
        if (amount < 0) {
            m_scrollYIncrement = -1.0;
            setScrollY();
            return;
        }
        auto pageSize = std::floor(m_numberOfLinesDisplayed);
        auto row = lineIndexToRow(m_state.m_cursorPosition.m_line);
        Coordinates position = m_state.m_cursorPosition;
        if (isMultiLineRow(row)) {
            position = unfoldedToFoldedCoords(m_state.m_cursorPosition);
            m_state.m_cursorPosition.m_column = std::max(m_state.m_cursorPosition.m_column, position.m_column);
            position.m_column = m_state.m_cursorPosition.m_column;
        }
        if (row < amount) {
            row = 0;
            m_state.m_cursorPosition.m_column = 0;
        } else {
            row -= amount;
            if (amount >= pageSize) {
                auto numberOfPagesToScroll = std::floor(amount / pageSize);
                auto numberOfAvailablePages = std::floor(m_topRow / pageSize);
                auto numberOfPages = std::min(numberOfPagesToScroll, numberOfAvailablePages);
                m_topRowToSet = m_topRow - numberOfPages * pageSize;
                setFirstRow();
            }
        }
        if (isMultiLineRow(row)) {
            auto lineLength = m_foldedLines[row].m_foldedLine.maxColumn();
            if (position.m_column < lineLength) {
                position = foldedToUnfoldedCoords(Coordinates(rowToLineIndex(row), position.m_column));
                m_state.m_cursorPosition = position;
            } else {
                position = foldedToUnfoldedCoords(Coordinates(rowToLineIndex(row), position.m_column));
                m_state.m_cursorPosition.m_line = position.m_line;
            }
        } else {
            row = std::clamp(row, 0.0f, getGlobalRowMax());
            m_state.m_cursorPosition.m_line = rowToLineIndex(row);
        }

        m_state.m_cursorPosition = avoidTabFiller(m_state.m_cursorPosition);

        if (oldPos != m_state.m_cursorPosition)
            selectUsingEnd(select, oldPos);
    }

    void TextEditor::moveDown(i32 amount, bool select) {
        m_lines.resetCursorBlinkTime();
        m_lines.moveDown(amount, select);
        setSelection(m_lines.m_interactiveSelection);

        m_lines.ensureCursorVisible();
    }

    void Lines::moveDown(i32 amount, bool select) {
        auto oldPos = m_state.m_cursorPosition;
        if (amount < 0) {
            m_scrollYIncrement = 1.0;
            setScrollY();
            return;
        }
        auto pageSize = std::floor(m_numberOfLinesDisplayed);
        auto row = lineIndexToRow(oldPos.m_line);
        auto column = oldPos.m_column;

        if (row + amount > getGlobalRowMax() && column >= lineMaxColumn(rowToLineIndex(getGlobalRowMax()))) {
            row += amount;
            row = std::clamp(row, 0.0F, getGlobalRowMax());
            m_state.m_cursorPosition.m_line = rowToLineIndex(row);
            m_topRowToSet = m_topRow + amount;
            m_topRowToSet = std::clamp(m_topRowToSet, 0.0F, getGlobalRowMax());
            setFirstRow();
            ensureCursorVisible();
            return;
        }

        row = lineIndexToRow(m_state.m_cursorPosition.m_line);
        Coordinates position = m_state.m_cursorPosition;
        if (isMultiLineRow(row)) {
            position = unfoldedToFoldedCoords(m_state.m_cursorPosition);
            m_state.m_cursorPosition.m_column = std::max(m_state.m_cursorPosition.m_column, position.m_column);
            position.m_column = m_state.m_cursorPosition.m_column;
        }
        if (row + amount > getGlobalRowMax()) {
            row = getGlobalRowMax();
            m_state.m_cursorPosition.m_column = lineMaxColumn(rowToLineIndex(row));
        } else {
            row += amount;
            if (amount >= pageSize) {
                auto numberOfPagesToScroll = std::floor(amount / pageSize);
                auto numberOfAvailablePages = std::floor((getGlobalRowMax() - m_topRow) / pageSize);
                auto numberOfPages = std::min(numberOfPagesToScroll, numberOfAvailablePages);
                m_topRowToSet = m_topRow + numberOfPages * pageSize;
                setFirstRow();
            } else
                ensureCursorVisible();
        }
        if (isMultiLineRow(row)) {
            auto lineLength = m_foldedLines[row].m_foldedLine.maxColumn();
            if (position.m_column < lineLength) {
                position = foldedToUnfoldedCoords(Coordinates(rowToLineIndex(row), position.m_column));
                m_state.m_cursorPosition = position;
            } else {
                position = foldedToUnfoldedCoords(Coordinates(rowToLineIndex(row), position.m_column));
                m_state.m_cursorPosition.m_line = position.m_line;
            }
        } else {
            row = std::clamp(row, 0.0f, getGlobalRowMax());
            m_state.m_cursorPosition.m_line = rowToLineIndex(row);
        }

        m_state.m_cursorPosition = avoidTabFiller(m_state.m_cursorPosition);


        if (m_state.m_cursorPosition != oldPos)
            selectUsingStart(select, oldPos);
    }

    void TextEditor::moveLeft(i32 amount, bool select, bool wordMode) {
        m_lines.resetCursorBlinkTime();
        m_lines.moveLeft(amount, select, wordMode);
        setSelection(m_lines.m_interactiveSelection);
        m_lines.ensureCursorVisible();
    }

    void Lines::moveLeft(i32 amount, bool select, bool wordMode) {
        auto oldPos = m_state.m_cursorPosition;
        if (amount < 0) {
            m_scrollXIncrement = -1.0;
            setScrollX();
            return;
        }

        auto foldedPos = unfoldedToFoldedCoords(oldPos);

        if (isEmpty() || foldedPos < Coordinates( 0, 0) || foldedPos == Invalid)
            return;

        auto lindex = foldedPos.m_line;
        auto lineMaxCol = lineMaxColumn(lindex);
        auto column = std::min(foldedPos.m_column, lineMaxCol);
        auto row = lineIndexToRow(lindex);

        while (amount-- > 0) {
            if (column == 0) {
                if (lindex == 0)
                    m_state.m_cursorPosition = Coordinates(0, 0);
                else
                    m_state.m_cursorPosition = foldedToUnfoldedCoords(lineCoordinates(rowToLineIndex(row - 1), -1));

            } else if (wordMode)
                m_state.m_cursorPosition = findPreviousWord(m_state.m_cursorPosition);
            else {
                auto coords = foldedToUnfoldedCoords(Coordinates(lindex, column - 1));
                auto colIndex = lineCoordsIndex(coords);
                if (!m_useSpacesForTabs && Flags(m_unfoldedLines[coords.m_line].m_flags[colIndex]).m_tabCommentDirectiveFlags.isTabCont()) {
                    i32 col = m_unfoldedLines[coords.m_line].m_flags.rfind(std::to_underlying(Line::TabCommentDirectiveValues::TabStart), coords.m_column);
                    m_state.m_cursorPosition = {coords.m_line, col};
                } else
                    m_state.m_cursorPosition = coords;
            }
        }

        selectUsingEnd(select, oldPos);
    }

    void TextEditor::moveRight(i32 amount, bool select, bool wordMode) {
        m_lines.resetCursorBlinkTime();
        m_lines.moveRight(amount, select, wordMode);
        setSelection(m_lines.m_interactiveSelection);
        m_lines.ensureCursorVisible();
    }

    void Lines::moveRight(i32 amount, bool select, bool wordMode) {
        auto oldPos = m_state.m_cursorPosition;
        if (amount < 0) {
            m_scrollXIncrement = 1.0;
            setScrollX();
            return;
        }

        auto foldedPos = unfoldedToFoldedCoords(oldPos);

        if (isEmpty() || foldedPos > lineCoordinates(-1, -1) || foldedPos == Invalid)
            return;

        auto lindex = foldedPos.m_line;
        auto line = (*this)[lindex];
        auto lineMaxColumn = line.maxColumn();
        auto column = std::min(foldedPos.m_column, lineMaxColumn);
        auto row = lineIndexToRow(lindex);

        while (amount-- > 0) {
            if (line.isEndOfLine(foldedPos.m_column)) {
                if (isEndOfFile(foldedPos))
                    m_state.m_cursorPosition = lineCoordinates(-1, -1);
                else
                    m_state.m_cursorPosition = foldedToUnfoldedCoords(Coordinates(rowToLineIndex(row + 1), 0));

            } else if (wordMode)
                m_state.m_cursorPosition = findNextWord(m_state.m_cursorPosition);
            else {
                auto coords = foldedToUnfoldedCoords(Coordinates(lindex, column));
                auto colIndex = lineCoordsIndex(coords);
                if (!m_useSpacesForTabs && Flags(m_unfoldedLines[coords.m_line].m_flags[colIndex]).m_tabCommentDirectiveFlags.isTabStart()) {
                    std::string::size_type col = m_unfoldedLines[coords.m_line].m_flags.find_first_not_of(std::to_underlying(Line::TabCommentDirectiveValues::TabFiller), coords.m_column + 1);
                    if (col != std::string::npos)
                        m_state.m_cursorPosition = {coords.m_line, static_cast<i32>(col)};
                    else
                        m_state.m_cursorPosition = {coords.m_line, lineMaxColumn};
                } else
                    m_state.m_cursorPosition = foldedToUnfoldedCoords(Coordinates(lindex, column + 1));;
            }
        }

        selectUsingStart(select, oldPos);
    }

    void TextEditor::moveTop(bool select) {
        m_lines.resetCursorBlinkTime();
        auto oldPos = m_lines.m_state.m_cursorPosition;
        m_lines.setCursorPosition(m_lines.lineCoordinates(0, 0), false);

        if (m_lines.m_state.m_cursorPosition != oldPos) {
            if (select) {
                m_lines.m_interactiveSelection = Range(m_lines.m_state.m_cursorPosition, oldPos);
            } else
                m_lines.m_interactiveSelection.m_start = m_lines.m_interactiveSelection.m_end = m_lines.m_state.m_cursorPosition;
            setSelection(m_lines.m_interactiveSelection);
        }
    }

    void TextEditor::moveBottom(bool select) {
        m_lines.resetCursorBlinkTime();
        auto oldPos = getCursorPosition();
        auto newPos = m_lines.lineCoordinates(-1, -1);
        m_lines.setCursorPosition(newPos, false);
        if (select) {
            m_lines.m_interactiveSelection = Range(oldPos, newPos);
        } else
            m_lines.m_interactiveSelection.m_start = m_lines.m_interactiveSelection.m_end = newPos;
        setSelection(m_lines.m_interactiveSelection);
    }

    void TextEditor::moveHome(bool select) {
        m_lines.resetCursorBlinkTime();
        m_lines.moveHome(select);
        setSelection(m_lines.m_interactiveSelection);
    }

    void Lines::moveHome(bool select) {
        i32 home;
        auto oldPos = unfoldedToFoldedCoords(m_state.m_cursorPosition);
        auto row = lineIndexToRow(oldPos.m_line);
        auto lineIndex = oldPos.m_line;
        if (isMultiLineRow(row))
            lineIndex = m_foldedLines[row].m_full.m_start.m_line;
        auto leadingSpaces = m_leadingLineSpaces[lineIndex];
        auto columnIndex = std::min(oldPos.m_column, lineMaxColumn(lineIndex));
        if (leadingSpaces > 0 && (columnIndex > leadingSpaces || columnIndex == 0))
            home = leadingSpaces;
        else
            home = 0;

        setCursorPosition(Coordinates(lineIndex, home));

        if (m_state.m_cursorPosition != oldPos)
            selectUsingEnd(select, oldPos);
    }

    void TextEditor::moveEnd(bool select) {
        m_lines.resetCursorBlinkTime();
        m_lines.moveEnd(select);
        setSelection(m_lines.m_interactiveSelection);
    }

    void Lines::moveEnd(bool select) {
        auto oldPos = m_state.m_cursorPosition;
        auto row = lineIndexToRow(oldPos.m_line);
        if (isMultiLineRow(row)) {
            auto position = unfoldedToFoldedCoords(m_state.m_cursorPosition);
            m_state.m_cursorPosition.m_column = position.m_column;
            setCursorPosition(foldedToUnfoldedCoords(Coordinates( position.m_line, lineMaxColumn(position.m_line))));
        } else {
            row = std::clamp(row, 0.0f, getGlobalRowMax());
            m_state.m_cursorPosition.m_line = rowToLineIndex(row);
            setCursorPosition(lineCoordinates(m_state.m_cursorPosition.m_line, lineMaxColumn(oldPos.m_line)));
        }

        if (m_state.m_cursorPosition != oldPos)
            selectUsingStart(select, oldPos);

    }

    void Lines::setScrollY() {
        if (!m_withinRender) {
            m_setScrollY = true;
            return;
        } else {
            m_setScrollY = false;
            auto scrollY = ImGui::GetScrollY();
            m_scroll.y = std::clamp(scrollY + m_scrollYIncrement, 0.0f, ImGui::GetScrollMaxY());
            ImGui::SetScrollY(m_scroll.y);
        }
    }

    void Lines::setScrollX() {
        if (!m_withinRender) {
            m_setScrollX = true;
            return;
        } else {
            m_setScrollX = false;
            auto scrollX = ImGui::GetScrollX();
            m_scroll.x = std::clamp(scrollX + m_scrollXIncrement, 0.0f, ImGui::GetScrollMaxX());
            ImGui::SetScrollX(m_scroll.x);
        }
    }

    void Lines::setScroll(ImVec2 scroll) {
        if (m_withinRender) {
            ImGui::SetScrollX(scroll.x);
            ImGui::SetScrollY(scroll.y);
            m_setScroll = false;
        } else {
            m_scroll = scroll;
            m_setScroll = true;
        }
    }

    void TextEditor::setFocus(bool scrollToCursor) {
        m_lines.setFocusAtCoords(m_lines.m_state.m_cursorPosition, scrollToCursor);
    }

    void Lines::setFocusAtCoords(const Coordinates &coords, bool scrollToCursor) {
        m_focusAtCoords = coords;
        m_state.m_cursorPosition = coords;
        m_updateFocus = true;
        m_scrollToCursor = scrollToCursor;
    }

    void Lines::setCursorPosition(const Coordinates &position, bool unfoldIfNeeded, bool scrollToCursor) {
        auto positionCoordinates = lineCoordinates(position);
        if (m_state.m_cursorPosition != positionCoordinates)
            m_state.m_cursorPosition = positionCoordinates;

        m_unfoldIfNeeded = unfoldIfNeeded;
        m_focusAtCoords = m_state.m_cursorPosition;
        m_scrollToCursor = scrollToCursor;
        if (scrollToCursor)
            ensureCursorVisible();
    }

    void Lines::setCursorPosition() {
        setCursorPosition(m_state.m_selection.m_end);
    }

    void Lines::setEditorState(const Coordinates &coordinates, bool setInteractiveStart) {
        m_state.m_cursorPosition = m_interactiveSelection.m_end  =  coordinates;
        if (setInteractiveStart)
            m_interactiveSelection.m_start = coordinates;
        setSelection(m_interactiveSelection);
    }

    Coordinates Coordinates::sanitize(Lines &lines) {

        i32 lineCount = lines.size();
        if (lineCount == 0) {
            m_line = 0;
            m_column = 0;
            return *this;
        }
        m_line = mod(m_line, lineCount);

        auto maxColumn = lines.lineMaxColumn(m_line) + 1;
        m_column = mod(m_column, maxColumn);

        return *this;
    }

    Coordinates TextEditor::lineCoordinates(i32 lineIndex, i32 column)  {
        return m_lines.lineCoordinates(lineIndex, column);
    }

    Coordinates Lines::lineCoordinates(i32 lineIndex, i32 column)  {
        if (isEmpty())
            return {0, 0};
        Coordinates result(lineIndex, column);

        return result.sanitize(*this);
    }

    Coordinates TextEditor::lineCoordinates(const Coordinates &value)  {
        return m_lines.lineCoordinates(value);
    }

    Coordinates Lines::lineCoordinates(const Coordinates &value)  {
        auto result = value;

        return result.sanitize(*this);
    }

    Range TextEditor::lineCoordinates(const Range &value) {
        return m_lines.lineCoordinates(value);
    }

    Range Lines::lineCoordinates(const Range &value) {
        auto start = lineCoordinates(value.m_start);
        auto end = lineCoordinates(value.m_end);
        if (start == Invalid || end == Invalid)
            return {Invalid, Invalid};
        if (start > end) {
            std::swap(start, end);
        }
        return {start, end};
    }

    void Lines::advance(Coordinates &coordinates) {
        if (isEndOfFile(coordinates))
            return;
        if (isEndOfLine(coordinates)) {
            auto row = lineIndexToRow(coordinates.m_line);
            coordinates.m_line = rowToLineIndex(row + 1);

            coordinates.m_column = 0;
            return;
        }
        auto &line = m_unfoldedLines[coordinates.m_line];
        i64 column = coordinates.m_column;
        std::string lineChar = line[column];
        auto incr = stringCharacterCount(lineChar);
        coordinates.m_column += incr;
    }

    Coordinates Lines::findWordStart(const Coordinates &from) {
        Coordinates at = lineCoordinates(from);
        if (at.m_line >= size())
            return at;

        auto &line = m_unfoldedLines[at.m_line];
        auto charIndex = lineCoordsIndex(at);

        bool found = false;
        if (isWordChar(line.m_chars[charIndex])) {
            found = true;
            while (charIndex > 0 && isWordChar(line.m_chars[charIndex - 1]))
                --charIndex;
        } else if (charIndex > 0 && isWordChar(line.m_chars[charIndex - 1])) {
            found = true;
            --charIndex;
            while (charIndex > 0 && isWordChar(line.m_chars[charIndex - 1]))
                --charIndex;
        }
        if (!found) {
            while (charIndex > 0 && ispunct(line.m_chars[charIndex - 1])) {
                found = true;
                --charIndex;
            }
        }
        while (!found && charIndex > 0 && isspace(line.m_chars[charIndex - 1]))
            --charIndex;
        return lineIndexCoords(at.m_line + 1, charIndex);
    }

    Coordinates Lines::findWordEnd(const Coordinates &from) {
        Coordinates at = lineCoordinates(from);
        if (at.m_line >= size())
            return at;

        auto &line = m_unfoldedLines[at.m_line];
        auto charIndex = lineCoordsIndex(at);

        bool found = false;
        while (charIndex < (i32) line.m_chars.size() && isWordChar(line.m_chars[charIndex])) {
            found = true;
            ++charIndex;
        }
        if (!found) {
            while (charIndex < (i32) line.m_chars.size() && ispunct(line.m_chars[charIndex])) {
                found = true;
                ++charIndex;
            }
        }
        while (!found && charIndex < (i32) line.m_chars.size() && isspace(line.m_chars[charIndex]))
            ++charIndex;

        return lineIndexCoords(at.m_line + 1, charIndex);
    }

    Coordinates Lines::findNextWord(const Coordinates &from) {
        Coordinates at = unfoldedToFoldedCoords(from);
        if (at.m_line >= size())
            return from;

        auto &line = (*this)[at.m_line];
        auto charIndex = line.columnIndex(at.m_column);

        while (charIndex < (i32) line.m_chars.size() && isspace(line.m_chars[charIndex]))
            ++charIndex;
        bool found = false;
        while (charIndex < (i32) line.m_chars.size() && (isWordChar(line.m_chars[charIndex]))) {
            found = true;
            ++charIndex;
        }
        while (!found && charIndex < (i32) line.m_chars.size() && (ispunct(line.m_chars[charIndex])))
            ++charIndex;

        return foldedToUnfoldedCoords(lineIndexCoords(at.m_line + 1, charIndex));
    }

    Coordinates Lines::findPreviousWord(const Coordinates &from) {
        Coordinates at = unfoldedToFoldedCoords(from);
        if (at.m_line >= size())
            return from;

        auto &line = (*this)[at.m_line];
        auto charIndex = line.columnIndex(at.m_column);

        bool found = false;
        while (charIndex > 0 && isspace(line.m_chars[charIndex - 1]))
            --charIndex;

        while (charIndex > 0 && isWordChar(line.m_chars[charIndex - 1])) {
            found = true;
            --charIndex;
        }
        while (!found && charIndex > 0 && ispunct(line.m_chars[charIndex - 1]))
            --charIndex;

        return foldedToUnfoldedCoords(lineIndexCoords(at.m_line + 1, charIndex));
    }

    i32 Lines::leadingSpacesCount(const Coordinates &from) {
        auto lineIndex = from.m_line;
        if (lineIndex >= (i64) size())
            return 0;
        auto line = m_unfoldedLines[lineIndex];
        auto charIndex = lineCoordsIndex(from);
        return line.leadingSpacesCount(charIndex);
    }

    bool MatchedDelimiter::checkPosition(Lines *lines, const Coordinates &resultCoords) {
        auto columnIndex = lines->lineCoordsIndex(resultCoords);
        Flags flags(lines->m_unfoldedLines[resultCoords.m_line].m_flags[columnIndex]);
        if (flags.m_delimiterFlags.isDelimiter() && flags.m_delimiterFlags.isActionable()) {
            if (resultCoords != m_nearCursor) {
                switchActivePosition(lines, m_nearCursor, false);
                switchActivePosition(lines, m_matched, false);
                m_nearCursor = resultCoords;
                m_nearIsStart = flags.m_delimiterFlags.isStart();
                m_active = true;
            }
            return true;
        }
        return false;
    }

     Direction MatchedDelimiter::detectDirection(Lines *lines, const Coordinates &from) {
        auto start = lines->lineCoordinates(from);
        auto lineIndex = start.m_line;
        Direction result = Direction::None;
        Interval validLines(0,lines->size() - 1);
        if (start == Invalid || !validLines.contains(lineIndex, Include::Both))
            return result;
        auto line = lines->m_unfoldedLines[lineIndex].m_chars;
        Interval validColumns(0,line.size());
        auto charIndex = lines->lineCoordsIndex(start);
        if (!validColumns.contains(charIndex, Include::Both))
            return result;
        auto ch2 = line[charIndex];
        auto idx2 = s_delimiters.find(ch2);
         // no previous character
        if (charIndex == 0) {
            // no delimiters
            if (idx2 == std::string::npos)
                return result;
            else
                return Direction::CurrentOnly;
        }// charIndex > 0
        auto ch1 = line[charIndex - 1];
        auto idx1 = s_delimiters.find(ch1);
         // no delimiters
        if (idx1 == std::string::npos && idx2 == std::string::npos)
            return result;
        if (idx1 != std::string::npos && idx2 != std::string::npos) {
            // closing delimiter + any delimiter
            if (idx1 % 2)
                return Direction::PreviousFirst;
            // opening delimiter + opening delimiter
            else if (!(idx1 % 2) && !(idx2 % 2))
                return Direction::CurrentFirst;
        // only first delimiter
        } else if (idx1 != std::string::npos)
            return Direction::PreviousOnly;
        // only second delimiter
        else
            return Direction::CurrentOnly;

        return result;
    }

    void MatchedDelimiter::switchActivePosition(Lines *lines, const Coordinates &position, bool state) {
        auto pos = lines->lineCoordinates(position);
        auto lineIndex = pos.m_line;
        if (position == Invalid || position == InvalidEndCoordinates || lineIndex < 0 || lineIndex >= lines->size())
            return;

        auto columnIndex = lines->lineCoordsIndex(pos);
        auto &line = lines->m_unfoldedLines[lineIndex];
        if (columnIndex < 0 || columnIndex >= (i32) line.m_flags.size())
            return;
        Flags flags(line.m_flags[columnIndex]);

        if (!flags.m_delimiterFlags.isActionable()) {
            if (flags.m_delimiterFlags.isActive())
                flags.m_delimiterFlags.setActive(false);
            return;
        }

        if (flags.m_tabCommentDirectiveFlags.m_value != Line::TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
            flags.m_delimiterFlags.setActive(false);
        else
            flags.m_delimiterFlags.setActive(state);

        line.m_flags[columnIndex] = flags.operator u8();
        line.m_colorized = false;
    }

    bool MatchedDelimiter::cursorNearDelimiter(Lines *lines) {
        return coordinatesNearDelimiter(lines, lines->m_state.m_cursorPosition);
    }

    bool MatchedDelimiter::coordinatesNearDelimiter(Lines *lines, const Coordinates &from) {

        auto start = lines->lineCoordinates(from);
        if (lines->isEmpty() || start == Invalid)
            return false;
        auto lineIndex = start.m_line;
        auto charIndex = lines->lineCoordsIndex(start);
        Interval validLines(0, lines->size() - 1);
        Interval validColumns(0,lines->m_unfoldedLines[lineIndex].m_chars.size());
        if (!validLines.contains(lineIndex, Include::Both) || !validColumns.contains(charIndex, Include::Both))
            return false;
        auto direction1 = detectDirection(lines, start);
        auto charCoords = lines->lineIndexCoords(lineIndex + 1, charIndex);
        auto direction2 = Direction::CurrentOnly;
        if (direction1 == Direction::PreviousFirst || direction1 == Direction::CurrentOnly) {
            if (charCoords.m_column > 0) {
                Coordinates position = lines->lineCoordinates(charCoords.m_line, charCoords.m_column - 1);
                if (checkPosition(lines, position))
                    return true;
            }
            if (direction1 == Direction::PreviousFirst)
                direction2 = Direction::CurrentFirst;
        } else if (direction1 == Direction::PreviousOnly || direction1 == Direction::CurrentFirst) {
            if (checkPosition(lines, charCoords))
                return true;
            if (direction1 == Direction::CurrentFirst)
                direction2 = Direction::PreviousFirst;
        }
        if (direction2 != Direction::CurrentOnly) {
            if (charCoords.m_column + static_cast<i32>(direction2) >= 0) {
                auto position = lines->lineCoordinates(charCoords.m_line, charCoords.m_column + static_cast<i32>(direction2));
                if (checkPosition(lines, position))
                    return true;
            }
        }
        u64 result;
        auto strLine = lines->m_unfoldedLines[lineIndex].m_chars;
        if (charIndex == 0) {
            if (strLine[0] == ' ')
                result = std::string::npos;
            else
                result = 0;
        } else
            result = strLine.find_last_not_of(' ', charIndex - 1);
        if (result != std::string::npos) {
            auto resultCoords = lines->lineIndexCoords(lineIndex + 1, result);
            if (checkPosition(lines, resultCoords))
                return true;
        }
        result = strLine.find_first_not_of(' ', charIndex);
        if (result != std::string::npos) {
            auto resultCoords = lines->lineIndexCoords(lineIndex + 1, result);
            if (checkPosition(lines, resultCoords))
                return true;
        }
        if (isActive()) {
            switchActivePosition(lines, m_nearCursor, false);
            switchActivePosition(lines, m_matched, false);
            m_active = false;
        }
        if (!isActive()) {
            m_nearCursor = Invalid;
            m_matched = Invalid;
        }
        return false;
    }

    Line *MatchedDelimiter::getLine(Lines *lines, i32 lineIndex, bool folded) {
        if (folded)
            return &((*lines)[lineIndex]);

        return &lines->m_unfoldedLines[lineIndex];
    }

    void MatchedDelimiter::findMatchingDelimiter(Lines *lines) {
        bool active = false;
        Coordinates matched;

        // First check if match is on same line.
        auto result = lines->findLineDelimiterMatches(m_nearCursor.m_line);

        for (auto &match: result) {
            if (m_nearIsStart && match.m_start == m_nearCursor.m_column) {
                matched = lines->lineCoordinates(m_nearCursor.m_line, match.m_end);
                active = true;
                break;
            }
            if (!m_nearIsStart && match.m_end == m_nearCursor.m_column) {
                matched = lines->lineCoordinates(m_nearCursor.m_line, match.m_start);
                active = true;
                break;
            }
        }

        if (!active) {
            auto nearDelimiter = lines->at(m_nearCursor);
            std::string::size_type idx;
            if (m_nearIsStart)
                idx = s_openDelimiters.find(nearDelimiter);
            else
                idx = s_closeDelimiters.find(nearDelimiter);
            for (auto block: lines->m_codeBlocks.m_blocks) {
                if (idx != std::string::npos && block.contains(m_nearCursor, Include::Both) && lines->m_codeBlocks.m_terminated[block] && lines->m_codeBlocks.m_actionable[block]) {
                    if (m_nearIsStart) {
                        auto matchedDelimiter = lines->at(block.m_end);
                        if (matchedDelimiter != s_closeDelimiters[idx])
                            continue;
                        matched = block.m_end;
                    } else {
                        auto delimCoords = lines->m_codeBlocks.m_delimiterRanges[block];//lines->findDelimiterCoordinates(block);
                        auto matchedDelimiter = lines->at(delimCoords.m_start);
                        if (matchedDelimiter != s_openDelimiters[idx])
                            continue;
                        matched = delimCoords.m_start;
                    }
                    active = true;
                    break;
                }
            }
        }
        if (active) {
            if (m_active)
                switchActivePosition(lines, m_matched, false);
            else
                m_active = active;
            m_matched = matched;
            switchActivePosition(lines, m_nearCursor, true);
            switchActivePosition(lines, m_matched, true);
        } else {
            m_active = false;
            if (m_nearCursor != Invalid) {
                switchActivePosition(lines, m_nearCursor, false);
                m_nearCursor = Invalid;
            }
            if (m_matched != Invalid) {
                switchActivePosition(lines, m_matched, false);
                m_matched = Invalid;
            }
        }
    }
}
