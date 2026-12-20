#include <ui/text_editor.hpp>
#include <ui/line_comment.hpp>
#include <algorithm>
#include <ranges>
#include <string>
#include <regex>
#include <cmath>
#include <utility>
#include <wolv/utils/string.hpp>
#include <hex/helpers/logger.hpp>
#ifndef IMHEX_TESTS
#include <popups/popup_question.hpp>
#endif
#include <hex/helpers/formatting.hpp>
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"

namespace hex::ui {
    using StringVector          = TextEditor::StringVector;
    using Range                 = TextEditor::Range;
    using FindReplaceHandler    = TextEditor::FindReplaceHandler;
    using Lines                 = TextEditor::Lines;
    using Line                  = TextEditor::Line;
    using UndoRecord            = TextEditor::UndoRecord;
    using UndoAction            = TextEditor::UndoAction;
    using StringPair            = std::pair<std::string, std::string>;


    TextEditor::TextEditor() {
        m_lines.m_startTime = ImGui::GetTime() * 1000;
        m_lines.m_unfoldedLines.emplace_back();
        m_lineSpacing = 1.0f;

        m_lines.m_state.m_cursorPosition = lineCoordinates( 0, 0);
        m_lines.m_state.m_selection.m_start = m_lines.m_state.m_selection.m_end = lineCoordinates( 0, 0);
    }

    TextEditor::~TextEditor() = default;

    std::string Lines::getRange(const Range &rangeToGet, Line::LinePart part) {
        std::string result;
        Range wholeFile = {{0, 0}, lineCoordinates(-1, -1)};
        if (rangeToGet.m_start == rangeToGet.m_end || !wholeFile.contains(rangeToGet, Include::Both))
            return result;

        auto selection = lineCoordinates(const_cast<Range &>(rangeToGet));
        std::vector<std::string> lines;
        std::ranges::transform(m_unfoldedLines | std::views::drop(selection.m_start.m_line) | std::views::take(selection.m_end.m_line - selection.m_start.m_line + 1),
                               std::back_inserter(lines), [part](const Line &line) { return line.part(part); }
        );
        auto text = wolv::util::combineStrings(lines, "\n");
        auto columns = selection.getSelectedColumns(this);
        if (columns == InvalidInterval)
            return result;
        result = text.substr(columns.m_start, columns.m_end - columns.m_start);
        return result;
    }

    StringVector Lines::getTextLines() const {
        StringVector result;

        result.reserve(size());

        for (const auto &line: m_unfoldedLines) {
            std::string text = line.m_chars;
            result.emplace_back(std::move(text));
        }

        return result;
    }

    StringVector TextEditor::getTextLines() const {
        return m_lines.getTextLines();
    }

    std::string TextEditor::getLineText(i32 lineIndex) {
        return m_lines.getRange({lineCoordinates(lineIndex, 0), lineCoordinates(lineIndex, -1)});
    }


    std::string Lines::getText(Line::LinePart part) {
        return getRange({{0, 0}, lineCoordinates(-1, -1)}, part);
    }

    void TextEditor::setText(const std::string &text, bool undo) {
        UndoRecord u;
        if (!m_lines.m_readOnly && undo) {
            u.m_before = m_lines.m_state;
            u.m_removedText = m_lines.getText();
            u.m_removedPlace = {0, 0};
        }
        auto vectorString = wolv::util::splitString(m_lines.preprocessText(text), "\n", false);
        auto lineCount = vectorString.size();
        if (lineCount == 0) {
            m_lines.m_unfoldedLines.resize(1);
            m_lines.m_unfoldedLines[0].clear();
            m_lines.m_unfoldedLines[0].m_lineIndex = 0;
        } else {
            u64 i = 0;
            m_lines.m_unfoldedLines.clear();
            m_lines.m_unfoldedLines.resize(lineCount);

            for (const auto &line: vectorString) {
                auto &unfoldedLine = m_lines.m_unfoldedLines[i];

                unfoldedLine.setLine(line);
                m_lines.replaceTabsWithSpaces(i);
                unfoldedLine.m_lineIndex = i;
                unfoldedLine.m_colorized = false;
                unfoldedLine.m_lineMaxColumn = stringCharacterCount(unfoldedLine.m_chars);
                i++;
            }
        }
        if (!m_lines.m_readOnly && undo) {
            u.m_addedText = text;
            u.m_addedPlace = {0, 0};
            u.m_after = m_lines.m_state;
            UndoRecords v;
            v.push_back(u);
            m_lines.addUndo(v);
        }
    }

    // This function is deigned to be used on the console.
    void Lines::appendLine(const std::string &value) {
        auto text = wolv::util::replaceStrings(preprocessText(value), "\000", ".");
        if (text.empty())
            return;

        auto size = this->size();
        if (size == 1 && m_unfoldedLines[0].empty()) {
            m_unfoldedLines[0].setLine(text);
            m_unfoldedLines[0].m_lineIndex = 0;
        } else
            insertLine(size, text, false);
    }

    void TextEditor::appendLine(const std::string &value) {
        m_lines.appendLine(m_lines.preprocessText(value));
        m_lines.replaceTabsWithSpaces(m_lines.size() - 1);
        if (m_lines.m_numberOfLinesDisplayed > m_lines.size())
            m_lines.m_topRowToSet = 0;
        else
            m_lines.m_topRowToSet = m_lines.size() - m_lines.m_numberOfLinesDisplayed;
        m_lines.setFirstRow();
    }

    void Lines::appendLines(std::vector<std::string> lines) {
        auto index = size();
        for (const auto& line : lines) {
            m_unfoldedLines.emplace_back(preprocessText(line), index);
            replaceTabsWithSpaces(index);
            index++;
        }
        m_globalRowMaxChanged = true;
    }

    // Does not check bounds. Should be called from insertLine(i32 index, const std::string &text) or createNewLines() only
    TextEditor::Line &Lines::createNewLine(i32 index, const std::string &text) {

        TextEditor::Line &result = *m_unfoldedLines.insert(m_unfoldedLines.begin() + index, Line(text, index));

        m_globalRowMaxChanged = true;
        syncBlockEnds();
        replaceTabsWithSpaces(index);

        if (isEmpty() || (index == size() && text.empty()))
            return result;

        result.m_colorized = false;

        return result;
    }

    void Lines::createNewLines(i32 index, const std::vector<std::string> &lines) {
        for (const auto& line : lines) {
            createNewLine(index, line);
            index++;
        }
    }

    void Lines::insertLine(i32 insertIndex, const std::string &text, bool indent) {

        if (insertIndex < 0 || insertIndex > size())
            return;

        auto &line = createNewLine(insertIndex, text);
        updateLineInfo();
        setFlags();

        if (indent) {
            auto idx = text.find_first_not_of(' ');
            if (idx == std::string::npos)
                idx = text.size();
            auto enclosing = m_codeBlocks.insertBlockLine(insertIndex);
            if (enclosing != InvalidRange)
                findIndentBlocksLocally(enclosing);
            else
                findIndentBlocks();
            calculateLineIndentations();
            i64 whitespaceSize = getLineIndentation(insertIndex);
            if (whitespaceSize >= 0) {
                auto trimmedLine = line.subLine(idx);
                line.clear();
                if (m_useSpacesForTabs)
                    line.append(std::string(whitespaceSize, ' '));
                else {
                    auto spaces = whitespaceSize % m_tabSize;
                    whitespaceSize -= spaces;
                    std::string flags = std::string(whitespaceSize, std::to_underlying(Line::TabCommentDirectiveValues::TabFiller));
                    for (i32 j = 0; j < whitespaceSize / m_tabSize; j++)
                        flags[j * m_tabSize] -= 1;
                    Line spacesLine(std::string(whitespaceSize, ' '), std::string(whitespaceSize, 0), flags);
                    line.append(spacesLine);
                    line.append(std::string(spaces, ' '));
                    whitespaceSize += spaces;
                }
                line.append(trimmedLine);
                m_leadingLineSpaces[insertIndex] = whitespaceSize;
            } else
                whitespaceSize = i32(idx);

            auto pos = lineCoordinates(insertIndex, whitespaceSize);
            setCursorPosition(pos);
        }

        line.m_colorized = false;
        m_textChanged = true;
    }

    i32 Lines::insertTextAt(Coordinates /* inout */ &where, const std::string &value, bool indent) {
        auto start = lineCoordinates(where);
        if (start == Invalid)
            return 0;

        auto &firstLine = m_unfoldedLines[start.m_line];
        bool lineClosedComment = firstLine.m_chars.contains("*/");
        bool lineContainedEndif = firstLine.m_chars.contains("#endif");
        bool lineClosesComment;
        bool lineContainsEndif;

        auto lines = wolv::util::splitString(value, "\n", false);
        auto lineCount = (i32) lines.size();
        Coordinates cursorFinal = start;
        if (lineCount == 1) {
            cursorFinal.m_column += (i32) lines[0].size();
            firstLine.insert(start.m_column, lines[0]);
            replaceTabsWithSpaces(start.m_line);
            firstLine.m_colorized = false;
            lines.clear();
        } else {
            cursorFinal.m_line += lineCount - 1;
            cursorFinal.m_column = (i32) lines[lineCount - 1].size();
            if (firstLine.size() > (u32) start.m_column) {
                lines[lineCount - 1].append(firstLine.substr(start.m_column));
                firstLine.erase(start.m_column);
            }
            firstLine.append(lines[0]);
            lines.erase(lines.begin());
        }

        lineClosesComment = firstLine.m_chars.contains("*/");
        lineContainsEndif = firstLine.m_chars.contains("#endif");
        if (!lines.empty()) {
            for (const auto &line: lines) {
                if (!lineClosesComment)
                    lineClosesComment = line.contains("*/");
                if (!lineContainsEndif)
                    lineContainsEndif = line.contains("#endif");
            }
            createNewLines(start.m_line + 1, lines);
            updateLineInfo();
            setFlags();

            if (indent) {
                auto inserted = insertOrRemoveBlockLines({start.m_line, start.m_line + lineCount - 1}, true);
                if (inserted != InvalidRange || !inserted.isSingleLine()) {
                    findIndentBlocksLocally(inserted);
                    calculateLineIndentations();
                }

                for (i32 i = 0; i < lineCount; i++) {
                    auto lineIndex = start.m_line + i;
                    auto &line = m_unfoldedLines[lineIndex];
                    auto whitespaceSize = getLineIndentation(lineIndex);
                    auto leadingSpaces = m_leadingLineSpaces[lineIndex];

                    if (whitespaceSize >= 0) {
                        if (whitespaceSize > leadingSpaces) {
                            if (m_useSpacesForTabs)
                                line.insert(line.begin(), std::string(whitespaceSize - leadingSpaces, ' '));
                            else {
                                line.erase(0, leadingSpaces);
                                auto spaces = whitespaceSize % m_tabSize;
                                whitespaceSize -= spaces;
                                std::string flags = std::string(whitespaceSize, std::to_underlying(Line::TabCommentDirectiveValues::TabFiller));
                                for (i32 j = 0; j < whitespaceSize / m_tabSize; j++)
                                    flags[j * m_tabSize] -= 1;
                                Line spacesLine(std::string(whitespaceSize, ' '), std::string(whitespaceSize, 0), flags);
                                line.insert(line.begin(), spacesLine.begin(), spacesLine.end());
                                line.insert(line.begin() + whitespaceSize, std::string(spaces, ' '));
                            }
                            line.m_colorized = false;
                        } else if (whitespaceSize < leadingSpaces) {
                            line.erase(0, leadingSpaces - whitespaceSize);
                            line.m_colorized = false;
                        }
                        m_leadingLineSpaces[lineIndex] = whitespaceSize;
                    }
                }
            }
        }

        if ((!lineClosedComment && lineClosesComment) || (!lineContainedEndif && lineContainsEndif)) {
            for (auto block : m_codeBlocks.m_blocks) {
                if (block.contains(start) && block != s_globalScope) {
                    colorizeLines(block.m_start.m_line, -1);
                    break;
                } else if (block == s_globalScope) {
                    colorizeLines(start.m_line, -1);
                }
            }
        }
        m_textChanged = true;
        setCursorPosition(cursorFinal);
        setSelection({cursorFinal, cursorFinal});
        return lineCount;
    }

    void Lines::insertText(const std::string &value) {
        insertTextAt(m_state.m_cursorPosition, value);

        refreshSearchResults();
    }

    void Lines::insertTab(bool shift) {
        if (m_readOnly)
            return;

        resetCursorBlinkTime();
        openFoldsWhenTyping();

        UndoRecord u;
        u.m_before = m_state;
        ON_SCOPE_EXIT {
            u.m_after = m_state;
            UndoRecords v;
            v.push_back(u);
            addUndo(v);
        };

        if (hasSelection()) {

            auto start = m_state.m_selection.m_start;
            auto end = m_state.m_selection.m_end;
            auto originalEnd = end;

            start.m_column = 0;

            if (end.m_column == 0 && end.m_line > 0)
                --end.m_line;
            if (end.m_line >= (i32) getGlobalRowMax())
                end.m_line = isEmpty() ? 0 : (i32) getGlobalRowMax();
            end.m_column = lineMaxColumn(end.m_line);

            auto removedRange = Range(start, end);
            u.m_removedPlace = start;
            u.m_removedText = getRange(removedRange);

            bool modified = false;

            for (i32 i = start.m_line; i <= end.m_line; i++) {
                auto &line = m_unfoldedLines[i];
                if (shift) {
                    if (!line.empty()) {
                        auto index = line.m_chars.find_first_not_of(' ', 0);
                        if (index == std::string::npos)
                            index = line.size() - 1;
                        if (index == 0) continue;
                        u64 spacesToRemove  = index % (u64) m_tabSize;
                        if (spacesToRemove == 0) spacesToRemove = m_tabSize;

                        spacesToRemove = std::min(spacesToRemove, (u64) line.size());
                        line.erase(line.begin(), spacesToRemove);
                        line.m_colorized = false;
                        modified = true;
                    }
                } else {
                    auto spacesToInsert = m_tabSize;
                    if (!m_useSpacesForTabs) {
                        std::string flags;
                        flags += std::to_underlying(Line::TabCommentDirectiveValues::TabStart);
                        if (spacesToInsert > 1)
                            flags += std::string(spacesToInsert - 1, std::to_underlying(Line::TabCommentDirectiveValues::TabFiller));
                        Line spaces(std::string(spacesToInsert, ' '),std::string(spacesToInsert, 0), flags);
                        line.insert(line.begin(), spaces.begin(), spaces.end());
                    } else {
                        std::string spaces(spacesToInsert, ' ');
                        line.insert(line.begin(), spaces.begin(), spaces.end());
                    }
                    line.m_colorized = false;
                    modified = true;
                }
            }

            if (modified) {
                Coordinates rangeEnd;
                if (originalEnd.m_column != 0) {
                    end = lineCoordinates(end.m_line, -1);
                    if (end == Invalid)
                        return;
                    rangeEnd = end;
                    u.m_addedText = getRange(Range(start, end));
                } else {
                    end = lineCoordinates(originalEnd.m_line, 0);
                    rangeEnd = lineCoordinates(end.m_line - 1, -1);
                    if (end == Invalid || rangeEnd == Invalid)
                        return;
                    u.m_addedText = getRange(Range(start, rangeEnd));
                }

                u.m_addedPlace = start;

                m_state.m_selection = Range(start, end);

                m_textChanged = true;
                ensureCursorVisible();
            }
            return;
        }

        auto coord = lineCoordinates(m_state.m_cursorPosition);
        u.m_addedPlace = coord;

        if (m_unfoldedLines.empty())
            m_unfoldedLines.emplace_back();

        auto &line = m_unfoldedLines[coord.m_line];
        auto charIndex = lineCoordsIndex(coord);
        if (!shift) {
            auto spacesToInsert = m_tabSize - (charIndex % m_tabSize);
            std::string spaces(spacesToInsert, ' ');
            if (!m_useSpacesForTabs) {
                std::string flags = std::string(spacesToInsert, std::to_underlying(Line::TabCommentDirectiveValues::TabFiller));
                flags[0] -= 1;
                Line spacesLine(spaces,std::string(spacesToInsert, 0), flags);
                line.insert(line.begin() + charIndex, spacesLine.begin(), spacesLine.end());
            } else
                line.insert(line.begin() + charIndex, spaces.begin(), spaces.end());

            line.m_colorized = false;
            setCursorPosition(lineIndexCoords(coord.m_line + 1, charIndex + spacesToInsert), false);
            u.m_addedText = spaces;
        } else {
            auto spacesToRemove = (charIndex % m_tabSize);
            if (spacesToRemove == 0) spacesToRemove = m_tabSize;
            spacesToRemove = std::min(spacesToRemove, (i32) line.size());
            auto removedSpaceCount = 0;
            for (i32 j = 0; j < spacesToRemove; j++) {
                if (*(line.begin() + (charIndex - 1)) == ' ') {
                    line.erase(line.begin() + (charIndex - 1));
                    charIndex -= 1;
                    removedSpaceCount++;
                }
            }
            std::string removedSpaces(removedSpaceCount, ' ');
            u.m_removedText = removedSpaces;
            u.m_removedPlace = lineCoordinates(coord.m_line, charIndex);
            line.m_colorized = false;
            setCursorPosition(lineIndexCoords(coord.m_line + 1, std::max(0, charIndex)), false);
        }
        m_textChanged = true;

        refreshSearchResults();
        ensureCursorVisible();
    }

    void Lines::insertNewline() {
        if (m_readOnly)
            return;

        resetCursorBlinkTime();
        openFoldsWhenTyping();

        UndoRecords v;
        UndoRecord u;

        ON_SCOPE_EXIT {
            u.m_after = m_state;
            v.push_back(u);
            addUndo(v);
        };

        if (hasSelection()) {
            u.m_before = m_state;
            u.m_removedText = getSelectedText();
            u.m_removedPlace = m_state.m_selection.m_start;
            deleteSelection();
            u.m_after = m_state;
            v.push_back(u);
            u.clear();
        }
        auto cursorPos = m_state.m_cursorPosition;
        auto coord = lineCoordinates(cursorPos);
        u.m_before = m_state;
        u.m_addedPlace = coord;

        if (m_unfoldedLines.empty())
            m_unfoldedLines.emplace_back();

        auto &line = m_unfoldedLines[coord.m_line];
        line.m_colorized = false;
        auto columnIndex = lineCoordsIndex(coord);
        auto leadingLineSpaces = m_leadingLineSpaces[coord.m_line];

        if (columnIndex <= leadingLineSpaces) {
            if (line.size() > (u32) leadingLineSpaces) {
                insertLine(coord.m_line, "");
                m_state.m_cursorPosition = lineIndexCoords(coord.m_line + 2, coord.m_column);
            } else
                insertLine(coord.m_line + 1, "");
        } else if (columnIndex == line.maxColumn()) {
            insertLine(coord.m_line + 1, "");
        } else {
            Blocks toUpdateStarts;
            Blocks toUpdateEnds;
            for (auto block : m_codeBlocks.m_blocks) {
                if (block.m_start.m_line == cursorPos.m_line && block.m_start >= cursorPos)
                    toUpdateStarts.insert(block);
                if (block.m_end.m_line == cursorPos.m_line && block.m_end >= cursorPos)
                    toUpdateEnds.insert(block);
            }
            for (auto block : toUpdateStarts) {
                Coordinates newStart = {cursorPos.m_line + 1, block.m_start.m_column - cursorPos.m_column};
                m_codeBlocks.relocateEnd(block, newStart, true);
            }
            for (auto block : toUpdateEnds) {
                Coordinates newEnd = {cursorPos.m_line + 1, block.m_end.m_column - cursorPos.m_column};
                m_codeBlocks.relocateEnd(block, newEnd, false);
            }

            auto toInsert = line.substr(columnIndex, (u64) -1);
            line.erase(line.begin() + columnIndex, (u64) -1);
            insertLine(coord.m_line + 1, toInsert);
        }
        u.m_addedText = "\n" + std::string(m_leadingLineSpaces[coord.m_line + 1], ' ');

        m_textChanged = true;
        refreshSearchResults();
        ensureCursorVisible();
    }

    void Lines::insertCharacter(ImWchar character) {
        if (m_readOnly)
            return;

        resetCursorBlinkTime();
        openFoldsWhenTyping();

        UndoRecords v;
        UndoRecord u;

        ON_SCOPE_EXIT {
            if (!v.empty())
                addUndo(v);
        };

        if (hasSelection()) {
            u.m_before = m_state;
            u.m_removedText = getSelectedText();
            u.m_removedPlace = m_state.m_selection.m_start;
            deleteSelection();
            u.m_after = m_state;
            v.push_back(u);
            u.clear();
        }

        auto coord = lineCoordinates(m_state.m_cursorPosition);

        if (m_unfoldedLines.empty())
            m_unfoldedLines.emplace_back();

        std::string buf;
        imTextCharToUtf8(buf, character);
        if (buf.empty())
            return;

        auto &line = m_unfoldedLines[coord.m_line];
        auto charIndex = lineCoordsIndex(coord);
        bool inCommentOrString;
        auto tmpCoord = Coordinates(coord.m_line, charIndex);
        inCommentOrString = this->inCommentOrString(tmpCoord);

        if (m_overwrite && charIndex < (i32) line.size()) {
            u.m_before = m_state;
            i64 column = coord.m_column;
            std::string c = line[column];
            auto d = c.size();

            u.m_removedPlace = m_state.m_cursorPosition;
            u.m_removedText = std::string(line.m_chars.begin() + charIndex, line.m_chars.begin() + charIndex + d);
            line.erase(line.begin() + charIndex, d);
            u.m_after = m_state;
            line.m_colorized = false;
            v.push_back(u);
            u.clear();
        }
        u.m_before = m_state;
        u.m_addedPlace = coord;
        auto charCount = stringCharacterCount(buf);
        bool stepBack =  false;
        if (m_autocompleteDelimiters && !inCommentOrString) {
            if (buf.size() == 1 && s_openDelimiters.contains(buf)) {
                auto idx = s_openDelimiters.find(buf);
                if (idx != std::string::npos) {
                    buf += s_closeDelimiters[idx];
                    stepBack = true;
                }
            }
            if (buf.size() == 1 && s_closeDelimiters.contains(buf) && buf == line.substr(charIndex, charCount))
                buf = "";

            std::map<char, char> quotes = {{'\"', (char) PaletteIndex::StringLiteral},
                                           {'\'', (char) PaletteIndex::CharLiteral}};
            for (auto [quote, color]: quotes) {
                if (buf[0] == quote) {
                    if ((buf != line.substr(charIndex, charCount) || line.m_colors[charIndex + 1] == color))  {
                        buf += quote;
                        stepBack = true;
                    } else
                        buf = "";
                    break;
                }
            }

            // The typed character is already the next one, so step over it.
            if (buf.empty()) {
                moveRight(1, false, false);
                setSelection(Range(m_state.m_cursorPosition, m_state.m_cursorPosition));
                ensureCursorVisible();
                return;
            }
        }
        bool lineClosedComment = line.m_chars.contains("*/");
        bool lineContainedEndif = line.m_chars.contains("#endif");
        auto lineCopy = line.m_chars;
        lineCopy.insert(charIndex, buf);
        bool lineClosesComment = lineCopy.contains("*/");
        bool lineContainsEndif = lineCopy.contains("#endif");
        bool found = false;
        i32 targetIndentation = 0;
        if ((m_languageDefinition.m_autoIndentation && s_closeDelimiters.contains(buf[0]) && !inCommentOrString) ||
            (!lineClosedComment && lineClosesComment) || (!lineContainedEndif && lineContainsEndif)) {

            auto idx = s_closeDelimiters.find(buf[0]);
            Range block;
            for (auto currentBlock: m_codeBlocks.m_blocks) {
                Flags flags(at(currentBlock.m_start, Line::LinePart::Flags, LineType::Unfolded));
                bool blockIsBlockComment = flags.m_tabCommentDirectiveFlags.isBlockComment() && !lineClosedComment && lineClosesComment;
                bool blockIsDeactivated = flags.m_tabCommentDirectiveFlags.isDeactivatedDirective() && !lineContainedEndif && lineContainsEndif;
                if (currentBlock.contains(coord) && m_codeBlocks.m_actionable.contains(currentBlock) && ((m_codeBlocks.m_actionable[currentBlock]
                                                                                                          && idx != std::string::npos && m_codeBlocks.m_delimiters[currentBlock].first[0] == s_openDelimiters[idx]) ||
                                                                                                         (!m_codeBlocks.m_actionable[currentBlock] && (blockIsBlockComment || blockIsDeactivated)))) {
                    block = currentBlock;
                    found = true;
                    break;
                }
            }

            if (found) {
                auto delimiters = m_codeBlocks.m_delimiters[block];
                delimiters.second = buf;
                auto delimiterRange = m_codeBlocks.m_delimiterRanges[block];
                delimiterRange.m_end = coord;
                m_codeBlocks.remove(block);
                block.m_end = coord;
                m_codeBlocks.insert(block, true, delimiters, delimiterRange, this);
                targetIndentation = m_leadingLineSpaces[block.m_start.m_line];
                if (m_lineIndentation.size() > (u32) coord.m_line)
                    m_lineIndentation[coord.m_line] = m_lineIndentation[block.m_start.m_line];
            }
        }

        insertTextAt(coord, buf, true);
        auto currentIndentation = m_leadingLineSpaces[coord.m_line];
        if (found) {
            if (targetIndentation < currentIndentation)
                line.erase(line.begin(), currentIndentation - targetIndentation);
            else if (currentIndentation < targetIndentation)
                line.insert(line.begin(), std::string(targetIndentation - currentIndentation, ' '));
        }
        if (stepBack)
            m_state.m_cursorPosition.m_column -= 1;
        u.m_addedText = buf;
        u.m_after = m_state;
        v.push_back(u);
        u.clear();

        u.m_after = m_state;
        v.push_back(u);
        m_textChanged = true;
        refreshSearchResults();
        ensureCursorVisible();
    }

    void TextEditor::deleteChar() {
        m_lines.resetCursorBlinkTime();

        if (m_lines.isEmpty() || m_lines.m_readOnly)
            return;

        UndoRecord u;
        u.m_before = m_lines.m_state;

        if (m_lines.hasSelection()) {
            u.m_removedText = m_lines.getSelectedText();
            u.m_removedPlace = m_lines.m_state.m_selection.m_start;
            m_lines.deleteSelection();
        } else {
            auto pos = m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition);
            m_lines.setCursorPosition(pos, false);
            auto &line = m_lines.m_unfoldedLines[pos.m_line];

            if (pos.m_column == line.maxColumn()) {
                if (pos.m_line == m_lines.size() - 1)
                    return;

                u.m_removedText = '\n';
                u.m_removedPlace = m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition);
                advance(u.m_removedPlace);

                auto &nextLine = m_lines.m_unfoldedLines[pos.m_line + 1];
                line.insert(line.end(), nextLine.begin(), nextLine.end());
                line.m_colorized = false;
                m_lines.removeLine(pos.m_line + 1);

            } else {
                i64 charIndex = m_lines.lineCoordsIndex(pos);
                u.m_removedPlace = m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition);
                u.m_removedText = m_lines.getRange({u.m_removedPlace,u.m_removedPlace+Coordinates(0, 1)});

                auto d = utf8CharLength(line[charIndex][0]);
                line.erase(line.begin() + charIndex, d);
                line.m_colorized = false;
            }

            m_lines.m_textChanged = true;
        }

        u.m_after = m_lines.m_state;
        UndoRecords v;
        v.push_back(u);
        m_lines.addUndo(v);
        m_lines.refreshSearchResults();
    }

    void Lines::backspace(bool undoSelectionFromState) {
        resetCursorBlinkTime();
        if (isEmpty() || m_readOnly)
            return;
        i32 deleteCount = 1;

        UndoRecord u;
        if (undoSelectionFromState)
            u.m_before = m_state;
        else {
            u.m_before.m_cursorPosition = m_state.m_cursorPosition;
            u.m_before.m_selection = {m_state.m_cursorPosition,m_state.m_cursorPosition};
        }

        bool indent = m_languageDefinition.m_autoIndentation;

        ON_SCOPE_EXIT {
            u.m_after = m_state;
            m_textChanged = true;
            UndoRecords v;
            v.push_back(u);
            addUndo(v);
            refreshSearchResults();
        };

        if (hasSelection()) {
            u.m_removedText = getSelectedText();
            u.m_removedPlace = m_state.m_selection.m_start;
            deleteSelection();
        } else {
            auto pos = lineCoordinates(m_state.m_cursorPosition);
            auto &line = m_unfoldedLines[pos.m_line];
            auto charIndex = lineCoordsIndex(pos);
            if (!indent) {
                if (charIndex > 0) {
                    if (Flags(line.m_flags[charIndex - 1]).m_tabCommentDirectiveFlags.isTabCont()) {
                        auto idx = line.m_flags.rfind(std::to_underlying(TabCommentDirectiveValues::TabStart), charIndex - 1);
                        deleteCount = charIndex - idx;
                    }
                    u.m_removedText = line.substr(charIndex - deleteCount, deleteCount);
                    u.m_removedPlace = lineCoordinates(pos.m_line, charIndex - deleteCount);
                    line.erase(line.begin() + (charIndex - deleteCount), deleteCount);
                    m_state.m_cursorPosition.m_column -= deleteCount;
                    line.m_colorized = false;
                    return;
                }
                if (pos.m_line > 0) {
                    u.m_removedText = "\n";
                    u.m_removedPlace = lineCoordinates(pos.m_line - 1, -1);
                    auto &previousLine = m_unfoldedLines[pos.m_line-1];
                    auto cursorIndex = previousLine.size();
                    previousLine.append(line);
                    previousLine.m_colorized = false;
                    removeLine(pos.m_line);
                    m_state.m_cursorPosition.m_line--;
                    m_state.m_cursorPosition.m_column = cursorIndex;
                    return;
                }
                return;
            }

            calculateLineIndentations();
            auto indentSize = std::floor(m_lineIndentation[pos.m_line]) * m_tabSize;
            auto leadingLineSpaces = m_leadingLineSpaces[pos.m_line];
            // cursor is amid leading spaces
            if (charIndex <= leadingLineSpaces) {
                // line is over-indented
                if (indentSize < leadingLineSpaces) {
                    auto spacesToRemove = leadingLineSpaces - indentSize;
                    u.m_removedText = std::string(spacesToRemove, ' ');
                    u.m_removedPlace = lineCoordinates(pos.m_line, indentSize);
                    line.erase(line.begin() + indentSize, spacesToRemove);
                    m_state.m_cursorPosition.m_column = indentSize;
                    m_leadingLineSpaces[pos.m_line] = indentSize;
                    // indentSize >= leadingLineSpaces
                } else {
                    auto spacesToRemove = std::string(leadingLineSpaces, ' ');
                    // move line to previous line if it exists
                    if (pos.m_line > 0) {
                        auto &previousLine = m_unfoldedLines[pos.m_line - 1];
                        // if previous line is more than just spaces move current line to its end and remove current line.
                        if (auto idx = previousLine.m_chars.find_first_not_of(' ', 0); idx != std::string::npos) {
                            u.m_removedText = "\n" + spacesToRemove;
                            u.m_removedPlace = lineCoordinates(pos.m_line - 1, -1);
                            setCursorPosition(u.m_removedPlace, false);

                            previousLine.append(line.subLine(leadingLineSpaces));
                            removeLine(pos.m_line);
                        }  else {
                            u.m_removedText = m_unfoldedLines[pos.m_line - 1].m_chars + "\n";
                            u.m_removedPlace = selectLineRange(pos.m_line - 1).m_start;
                            removeLine(pos.m_line - 1);

                            i32 spacesToAdd = indentSize - leadingLineSpaces;
                            if (spacesToAdd != 0) {
                                auto spacesToInsert = std::string(spacesToAdd, ' ');
                                previousLine.insert(previousLine.begin(), spacesToInsert.begin(), spacesToInsert.end());
                                m_state.m_cursorPosition.m_column = indentSize;
                                u.m_addedText = spacesToInsert;
                                u.m_addedPlace = lineCoordinates(pos.m_line - 1, 0);
                            }
                            if (pos.m_line < (i32) m_unfoldedLines.size())
                                m_leadingLineSpaces[pos.m_line] = indentSize;

                            m_state.m_cursorPosition.m_line -= 1;
                        }
                        // We are at the first line
                    } else {
                        i32 spacesToDelete = leadingLineSpaces;
                        line.erase(line.begin(), spacesToDelete);
                        u.m_removedText += std::string(spacesToDelete, ' ');
                        auto start = lineCoordinates(pos.m_line, 0);
                        u.m_removedPlace = start;
                        m_leadingLineSpaces[pos.m_line] = 0;
                    }
                }
                // cursor is amid text
            } else {
                pos.m_column -= 1;
                i64 columnIndex = lineCoordsIndex(pos);
                if (Flags(line.m_flags[columnIndex]).m_tabCommentDirectiveFlags.isTabCont()) {
                    auto idx = line.m_flags.rfind(std::to_underlying(TabCommentDirectiveValues::TabStart), columnIndex);
                    deleteCount = columnIndex - idx + 1;
                    columnIndex = idx;
                    pos.m_column = columnIndex;
                }

                std::string charToRemove = line.m_chars.substr(columnIndex, deleteCount);
                if (columnIndex < (i32) line.size() - 1 && m_autocompleteDelimiters) {
                    std::string charToRemoveNext = line[columnIndex + 1];
                    std::string openDelimiters = s_openDelimiters + "\"'";
                    std::string closeDelimiters = s_closeDelimiters + "\"'";
                    if (openDelimiters.contains(charToRemove)) {
                        auto idx = openDelimiters.find(charToRemove);
                        if (idx != std::string::npos && charToRemoveNext == std::string(1, closeDelimiters[idx])) {
                            charToRemove += charToRemoveNext;
                            m_state.m_cursorPosition.m_column += 1;
                        }
                    }
                }
                u.m_removedPlace = pos;
                u.m_removedText = charToRemove;
                auto charStart = lineCoordsIndex(pos);
                auto charEnd = lineCoordsIndex(m_state.m_cursorPosition);
                line.erase(line.begin() + charStart, charEnd - charStart);
                m_state.m_cursorPosition = pos;
            }
            m_textChanged = true;
            line.m_colorized = false;
            ensureCursorVisible();
        }
    }


    void Lines::deleteRange(const Range &rangeToDelete) {
        if (m_readOnly)
            return;
        Range selection = lineCoordinates(const_cast<Range &>(rangeToDelete));

        if (selection.isSingleLine()) {
            auto columns = selection.getSelectedColumns(this);
            auto &line = m_unfoldedLines[selection.m_start.m_line];
            line.erase(columns.m_start, columns.m_end - columns.m_start);
        } else {
            auto lines = selection.getSelectedLines();
            auto &firstLine = m_unfoldedLines[lines.m_start];
            auto &lastLine = m_unfoldedLines[lines.m_end];
            auto firstColumn = selection.m_start.m_column;
            auto lastColumn = selection.m_end.m_column;
            firstLine.erase(firstColumn, -1);
            lastLine.erase(0, lastColumn);

            if (!lastLine.empty()) {
                firstLine.insert(firstLine.end(), lastLine.begin(), lastLine.end());
                firstLine.m_colorized = false;
            }
            if (lines.m_start + 1 < lines.m_end)
                removeLines(Interval(lines.m_start + 1, lines.m_end));
            else
                removeLine(lines.m_end);
            m_globalRowMaxChanged = true;
        }

        m_textChanged = true;
    }

    void TextEditor::deleteWordLeft() {
        const auto wordEnd = getCursorPosition();
        setSelection(Range(m_lines.findPreviousWord(wordEnd), wordEnd));
        backspace(false);
    }

    void TextEditor::deleteWordRight() {
        const auto wordStart = getCursorPosition();
        setSelection(Range(wordStart, m_lines.findNextWord(wordStart)));
        backspace(false);
    }

    void Lines::removeLines(Interval lines) {

        // use clamp to ensure valid results instead of assert.
        auto start = std::clamp(lines.m_start, 0, size() - 1);
        auto end = std::clamp(lines.m_end, 0, size() - 1);

        m_unfoldedLines.erase(m_unfoldedLines.begin() + start, m_unfoldedLines.begin() + end + 1);
        syncBlockEnds();

        auto linesToUpdate = insertOrRemoveBlockLines(lines, false);
        if (linesToUpdate != InvalidRange)
            findIndentBlocksLocally(linesToUpdate);
        updateLineInfo();
        m_textChanged = true;
        m_globalRowMaxChanged = true;
    }

    void Lines::removeLine(i32 index) {
        removeLines(Interval(index, index));
    }

    void Lines::calculateLineIndentations() {
        m_lineIndentation.clear();
        m_lineIndentation.resize(size(), -1);
        StringPair delimiters = {"", ""};
        m_codeBlocks.insert(s_globalScope, false, delimiters, s_globalScope, this);
        m_codeBlocks.setBlocksContained();
        if (m_codeBlocks.m_contained.contains(s_globalScope)) {
            auto blocks = m_codeBlocks.m_contained[s_globalScope];
            for (auto &block: blocks)
                setLineIndentationForBlock(block, 0);
        }
        setLineIndentationForBlockInterior(s_globalScope, 0, true);
    }

    void Lines::setLineIndentationForBlock(const Range &block, i32 indentation) {
        i32 linesStart = block.m_start.m_line;

        if (m_lineIndentation[linesStart] == -1)
            m_lineIndentation[linesStart] = indentation;

        if (block.m_end.m_line != s_largestI32) {
            i32 linesEnd = block.m_end.m_line;
            auto delimiter = m_codeBlocks.m_delimiters[block].first;
            if ((delimiter == "if" || delimiter == "for" || delimiter == "while" || delimiter == "else" ))
                linesEnd += 1;

            if (m_lineIndentation[linesEnd] == -1)
                m_lineIndentation[linesEnd] = indentation;
        }

        if (m_codeBlocks.m_contained.contains(block)) {
            auto blocks = m_codeBlocks.m_contained[block];
            for (auto &subBlock: blocks)
                setLineIndentationForBlock(subBlock, indentation + 1);
        }

        setLineIndentationForBlockInterior(block, indentation + 1, m_codeBlocks.m_delimiters[block].first == "{");
    }

    void Lines::setLineIndentationForBlockInterior(const Range &block, i32 indentation, bool braces) {
        i32 lineStart = 0;
        if (block != s_globalScope)
            lineStart = block.m_start.m_line + 1;
        i32 linesEnd = size();
        auto delimiter = m_codeBlocks.m_delimiters[block].first;
        if (block.m_end.m_line != s_largestI32) {
            linesEnd = block.m_end.m_line;
            if ((delimiter == "if" || delimiter == "for" || delimiter == "while" || delimiter == "else" ))
                linesEnd += 1;
        }

        if (lineStart >= linesEnd)
            return;

        i32 i = lineStart;
        if (delimiter == "#include" || delimiter == "import" || delimiter == "#ifdef" || delimiter == "#ifndef" || delimiter == "//" || delimiter == "///" ) {
            for (; i < linesEnd; i++) {
                if (m_lineIndentation[i] == -1)
                    m_lineIndentation[i] = indentation - 1;
            }
            return;
        }

        auto delimiterCoordinates = m_codeBlocks.m_delimiterRanges[block];
        if (block != s_globalScope && delimiterCoordinates.m_start.m_line > block.m_start.m_line) {
            for (; i <= delimiterCoordinates.m_start.m_line; i++)
                m_lineIndentation[i] = indentation - 1;
        }

        while (i < linesEnd) {
            if (isBlank(i)) {
                if (m_lineIndentation[i] == -1)
                    m_lineIndentation[i] = indentation;
            } else if (m_lineIndentation[i] == -1)
                break;
            i++;
        }

        if (i == linesEnd)
            return;

        if (m_lineIndentation[i] == -1)
            m_lineIndentation[i] = indentation;
        i++;


        while (i < linesEnd) {
            auto line = m_unfoldedLines[i - 1];
            auto trimmedChars = line.trim(TrimMode::TrimBoth).m_chars;
            u64 lastIndex = static_cast<u64>(-1);
            Flags flags(line.at(lastIndex, Line::LinePart::Flags));
            if (!isBlank(i - 1) && !trimmedChars.ends_with(';') && braces && !trimmedChars.ends_with('}') && !trimmedChars.starts_with('#') &&
                !trimmedChars.starts_with("/") && !trimmedChars.ends_with('/') && !trimmedChars.ends_with(',') && !flags.m_tabCommentDirectiveFlags.isSingleLineComment()) {
                if (m_lineIndentation[i] == -1) {
                    m_lineIndentation[i] = indentation + 1.5;
                    i++;
                    while (i < linesEnd) {
                        trimmedChars = m_unfoldedLines[i - 1].trim(TrimMode::TrimBoth).m_chars;
                        if (trimmedChars.ends_with(';') || trimmedChars.ends_with(")")) {
                            if (m_lineIndentation[i] == -1)
                                m_lineIndentation[i] = indentation;
                            break;
                        }
                        if (m_lineIndentation[i] == -1) {
                            m_lineIndentation[i] = indentation + 1.5;
                        } else
                            break;
                    }
                }
            } else if (m_lineIndentation[i] == -1)
                m_lineIndentation[i] = indentation;
            i++;
        }
    }

    i32 Lines::getLineIndentation(i32 lineIndex) {
        if (!m_languageDefinition.m_autoIndentation)
            return 0;
        lineIndex = mod(lineIndex, size());
        if (lineIndex == 0)
            return 0;
        if (m_codeBlocks.m_endsLineMap.contains(lineIndex)) {
            Coordinates blockEnd = std::prev(m_codeBlocks.m_endsLineMap.equal_range(lineIndex).second)->second;
            if (m_codeBlocks.m_ends.contains(blockEnd)) {
                auto blockStart = m_codeBlocks.m_ends[blockEnd];
                auto delimiter = m_codeBlocks.m_delimiters[{blockStart, blockEnd}].first;
                if (delimiter != "if" && delimiter != "for" && delimiter != "while" && delimiter != "else")
                    return m_leadingLineSpaces[m_codeBlocks.m_ends[blockEnd].m_line];
            }
        }
        if (m_lineIndentation[lineIndex] > std::floor(m_lineIndentation[lineIndex]))
            return m_leadingLineSpaces[lineIndex - 1] + (std::floor(m_lineIndentation[lineIndex]) - std::floor(m_lineIndentation[lineIndex - 1])) * m_tabSize;

        i32 i = lineIndex - 1;
        while (i > 0 && m_lineIndentation[i] > std::floor(m_lineIndentation[i]))
            i--;
        return m_leadingLineSpaces[i] + (std::floor(m_lineIndentation[lineIndex]) - std::floor(m_lineIndentation[i])) * m_tabSize;
    }

    void Lines::openFoldsWhenTyping() {
        if (!m_codeFoldsDisabled) {
            auto row = lineIndexToRow(m_state.m_cursorPosition.m_line);
            if (m_foldedLines.contains(row)) {
                auto foldedLine = m_foldedLines[row];
                auto foldedCoords = unfoldedToFoldedCoords(m_state.m_cursorPosition);
                if (foldedLine.m_foldedLine.m_chars[foldedCoords.m_column] == '.') {
                    auto keyCount = foldedLine.m_blocks.size();
                    for (u32 i = 0; i < keyCount; i++) {
                        if (foldedCoords.m_column >= foldedLine.m_ellipsisIndices[i] &&
                            foldedCoords.m_column <= foldedLine.m_ellipsisIndices[i] + 3) {
                            openCodeFold(m_foldedLines[row].m_blocks[i]);
                            return;
                        }
                    }
                }
            }
        }
    }

    std::string Lines::getSelectedText(Line::LinePart part) {
        return getRange(m_state.m_selection, part);
    }

    void Lines::indentSelection() {
        if (!hasSelection())
            indentSelection(Range(lineIndexCoords(0, 0), lineIndexCoords(- 1, -1)));
        indentSelection(m_state.m_selection);
    }

    void Lines::indentSelection(const Range &selection) {
        Interval lines = selection.getSelectedLines();
        for (i32 i = lines.m_start; i <= lines.m_end; i++) {
            auto &line = m_unfoldedLines[i];
            auto numberOfSpacesToRemove = m_leadingLineSpaces[i];
            auto numberOfSpacesToAdd = getLineIndentation(i);
            if (numberOfSpacesToRemove == numberOfSpacesToAdd)
                continue;
            if (numberOfSpacesToRemove > numberOfSpacesToAdd) {
                line.erase(line.begin(), numberOfSpacesToRemove - numberOfSpacesToAdd);
                line.m_colorized = false;
            } else {
                line.insert(line.begin(), std::string(numberOfSpacesToAdd - numberOfSpacesToRemove, ' '));
                line.m_colorized = false;
            }
        }
    }

    void Lines::setSelection(const Range &selection) {
        m_state.m_selection = lineCoordinates(const_cast<Range &>(selection));
    }

    void TextEditor::setSelection(const Range &selection) {
        m_lines.setSelection(selection);
    }

    Range Lines::getSelection() const {
        return m_state.m_selection;
    }

    Range TextEditor::getSelection() const {
        return m_lines.getSelection();
    }

    void TextEditor::selectWordUnderCursor() {
        auto wordStart = findWordStart(getCursorPosition());
        setSelection(Range(wordStart, findWordEnd(wordStart)));
    }

    Range Lines::selectLinesRange(Interval interval) {
        return {lineCoordinates(interval.m_start, 0), lineCoordinates(interval.m_end, -1)};
    }

    Range Lines::selectLineRange(i32 lineIndex) {
        return selectLinesRange(Interval(lineIndex, lineIndex));
    }

    void Lines::addUndo(UndoRecords records) {
        if (m_readOnly)
            return;

        m_undoBuffer.resize(m_undoIndex + 1);
        m_undoBuffer.back() = UndoAction(records);
        m_undoIndex++;
    }

    void Lines::deleteSelection() {

        if (m_state.m_selection.m_end == m_state.m_selection.m_start)
            return;
        m_interactiveSelection = m_state.m_selection;

        deleteRange(m_interactiveSelection);
        m_interactiveSelection.m_end = m_interactiveSelection.m_start;

        setSelection(m_interactiveSelection);
        setCursorPosition(m_state.m_selection.m_start, false);
        refreshSearchResults();
    }

    void TextEditor::copy() {
        if (m_lines.hasSelection()) {
            ImGui::SetClipboardText(m_lines.getSelectedText(Line::LinePart::TabbedChars).c_str());
        } else {
            if (!m_lines.isEmpty()) {
                std::string str;
                const auto &line = m_lines.m_unfoldedLines[m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition).m_line];
                std::ranges::copy(line.m_chars, std::back_inserter(str));
                ImGui::SetClipboardText(str.c_str());
            }
        }
    }

    void TextEditor::cut() {
        if (m_lines.m_readOnly) {
            copy();
        } else {
            if (!m_lines.hasSelection()) {
                auto lineIndex = m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition).m_line;
                if (lineIndex < 0 || lineIndex >= m_lines.size())
                    return;
                setSelection(Range(m_lines.lineCoordinates(lineIndex, 0), m_lines.lineCoordinates(lineIndex + 1, 0)));
            }
            UndoRecord u;
            u.m_before = m_lines.m_state;
            u.m_removedText = m_lines.getSelectedText();
            u.m_removedPlace = m_lines.m_state.m_selection.m_start;

            copy();
            m_lines.deleteSelection();

            u.m_after = m_lines.m_state;
            UndoRecords v;
            v.push_back(u);
            m_lines.addUndo(v);
        }
        m_lines.refreshSearchResults();
    }

    void Lines::paste(const char *clipText) {
        UndoRecord u;
        if (clipText != nullptr) {
            auto clipTextStr = preprocessText(clipText);
            u.m_before = m_state;

            if (hasSelection()) {
                u.m_removedText = getSelectedText();
                u.m_removedPlace = m_state.m_selection.m_start;
                deleteSelection();
                findDelimiters();
                setIndentBlocks();
            }

            auto start = m_state.m_cursorPosition;
            i32 indentBeforeInsertion = 0;
            if (start.m_line < (i32) m_leadingLineSpaces.size())
                indentBeforeInsertion = m_leadingLineSpaces[start.m_line];
            u.m_addedPlace = start;
            insertTextAt(start, clipTextStr);
            i32 indentAfterInsertion = 0;
            if (start.m_line < (i32)m_leadingLineSpaces.size())
                indentAfterInsertion = m_leadingLineSpaces[start.m_line];
            u.m_addedPlace.m_column += indentAfterInsertion - indentBeforeInsertion;
            if (indentBeforeInsertion > indentAfterInsertion)
                u.m_addedText = std::string(indentBeforeInsertion - indentAfterInsertion, ' ');
            u.m_addedText += clipTextStr;

            auto addedRangeEnd = m_state.m_cursorPosition;

            setSelection(Range(addedRangeEnd, addedRangeEnd));
            u.m_after = m_state;
            UndoRecords v;
            v.push_back(u);
            addUndo(v);
        }
        refreshSearchResults();
    }

    std::string::size_type Line::findmatchFromIndex(std::string::size_type delimiterIndex,  std::string::size_type lineIndex, std::set<TextEditor::Interval> &result) {
        std::string::size_type idx = lineIndex;
        std::string::size_type lineSize = size();
        while (idx < lineSize) {
            idx = m_chars.find_first_of(s_openDelimiters + s_closeDelimiters, idx);
            if (idx != std::string::npos) {
                char f = m_flags[idx];
                char c = m_chars[idx];
                bool isStartNotActionable = f == s_startOpenNotActionable.operator u8();
                bool isEndNotActionable = f == s_endOpenNotActionable.operator u8();
                if (s_openDelimiters.contains(c) || isStartNotActionable) {
                    if (auto nextDelimiterIdx = s_openDelimiters.find(c);  nextDelimiterIdx != std::string::npos || isStartNotActionable) {
                        if (isStartNotActionable)
                            nextDelimiterIdx = 4;
                        if (nextDelimiterIdx == 3 && idx > 0) {
                            auto i = idx - 1;
                            while (i != 0 && m_chars[i] == ' ')
                                i--;
                            if (m_colors[i] != (char) PaletteIndex::UserDefinedType) {
                                idx++;
                                continue;
                            }
                        }
                        auto matched = findmatchFromIndex(nextDelimiterIdx, idx + 1, result);
                        if (matched == std::string::npos)
                            return std::string::npos;
                        else {
                            result.insert({static_cast<i32>(idx), static_cast<i32>(matched)});
                            idx = matched + 1;
                        }
                    } else
                        return std::string::npos;
                } else if (s_closeDelimiters.contains(c) || isEndNotActionable) {
                    if (auto nextDelimiterIdx = s_closeDelimiters.find(c);  nextDelimiterIdx != std::string::npos || isEndNotActionable) {
                        if (isEndNotActionable)
                            nextDelimiterIdx = 4;
                        if (nextDelimiterIdx == delimiterIndex)
                            return idx;
                        else if (nextDelimiterIdx == 3) {
                            idx++;
                            continue;
                        } else
                            return std::string::npos;
                    }
                }
            } else
                return std::string::npos;
        }
        return std::string::npos;
    }

    std::set<TextEditor::Interval> Lines::findLineDelimiterMatches(i32 lineIndex) {
        auto &line = m_unfoldedLines[lineIndex];
        auto size = line.size();
        std::string::size_type idx = 0;
        std::set<TextEditor::Interval> result;

        while (idx < size) {
            idx = line.m_chars.find_first_of(s_openDelimiters, idx);
            std::string::size_type delimiterIndex = 0;
            if (idx == std::string::npos) {
                idx = line.m_flags.find_first_of(s_startOpenNotActionable.operator u8(), idx);
                if (idx == std::string::npos)
                    return result;
                delimiterIndex = 4;
            } else
                delimiterIndex = s_openDelimiters.find(line.m_chars[idx]);

            if (delimiterIndex == 3 && idx > 0) {
                auto i = line.m_chars.find_last_not_of(' ', idx - 1);
                if (i != std::string::npos && line.m_colors[i] != (char) PaletteIndex::UserDefinedType) {
                    idx++;
                    continue;
                }
            }

            auto match = line.findmatchFromIndex(delimiterIndex, idx + 1, result);

            if (match == std::string::npos)
                return result;
            else {
                result.insert({static_cast<i32>(idx), static_cast<i32>(match)});
                idx = match + 1;
            }
        }
        return result;
    }

    void TextEditor::toggleLineComment() {
        if (m_lines.m_readOnly)
            return;

        const auto &commentToken = m_lines.getLanguageDefinition().m_singleLineComment;
        if (commentToken.empty())
            return;

        // Typing moves the cursor but not the selection.
        const auto &state = m_lines.m_state;
        const auto selection = m_lines.lineCoordinates(m_lines.hasSelection() ? state.m_selection : Range(state.m_cursorPosition, state.m_cursorPosition));
        const i32 firstLine = selection.m_start.m_line;
        i32 lastLine = selection.m_end.m_line;

        // Skip a last line with no selected text, as Tab does.
        if (lastLine > firstLine && selection.m_end.m_column == 0)
            lastLine -= 1;

        StringVector oldLines;
        oldLines.reserve(lastLine - firstLine + 1);
        for (i32 line = firstLine; line <= lastLine; line += 1)
            oldLines.emplace_back(this->getLineText(line));

        const auto newLines = ui::toggleLineComments(oldLines, commentToken);
        if (newLines == oldLines)
            return;

        const Range wholeLines(Coordinates(firstLine, 0), m_lines.lineCoordinates(lastLine, -1));

        // One undo record, so one Ctrl+Z reverts every line.
        UndoRecord u;
        u.m_before = m_lines.m_state;

        this->setSelection(wholeLines);
        u.m_removedText = m_lines.getSelectedText();
        u.m_removedPlace = m_lines.m_state.m_selection.m_start;
        m_lines.deleteSelection();

        u.m_addedText = wolv::util::combineStrings(newLines, "\n");
        u.m_addedPlace = m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition);
        m_lines.insertText(u.m_addedText);

        // Keep the lines selected so another press reverts them.
        this->setSelection({u.m_addedPlace, m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition)});
        u.m_after = m_lines.m_state;

        UndoRecords records;
        records.push_back(u);
        m_lines.addUndo(records);
        m_lines.refreshSearchResults();
    }

    void TextEditor::paste() {
        if (m_lines.m_readOnly)
            return;

        const char *clipText = ImGui::GetClipboardText();
        if (clipText != nullptr) {
#ifndef IMHEX_TESTS
            auto lines = wolv::util::splitString(clipText, "\n", false);
            if (std::ranges::any_of(lines, [](const std::string &s) { return s.size() > 1024; })) {
                ui::PopupQuestion::open("hex.builtin.view.pattern_editor.warning_paste_large"_unlocalized, [this, clipText]() {
                    this->m_lines.paste(clipText);
                }, [] {});
            } else {
#endif
                m_lines.paste(clipText);
#ifndef IMHEX_TESTS
            }
#endif
        }
    }

    bool TextEditor::canUndo() {
        return !m_lines.m_readOnly && m_lines.m_undoIndex > 0;
    }

    bool TextEditor::canRedo() const {
        return !m_lines.m_readOnly && m_lines.m_undoIndex < (i32) m_lines.m_undoBuffer.size();
    }

    void TextEditor::undo() {
        if (canUndo()) {
            m_lines.m_undoIndex--;
            m_lines.m_undoBuffer[m_lines.m_undoIndex].undo(this);
        }
        m_lines.refreshSearchResults();
    }

    void TextEditor::redo() {
        if (canRedo()) {
            m_lines.m_undoBuffer[m_lines.m_undoIndex].redo(this);
            m_lines.m_undoIndex++;
        }
        m_lines.refreshSearchResults();
    }

    UndoRecord::UndoRecord(
            std::string addedText,
            Coordinates addedPlace,
            std::string removedText,
            Coordinates removedPlace,
            EditorState before,
            EditorState after) : m_addedText(std::move(addedText)), m_addedPlace(addedPlace), m_removedText(std::move(removedText)), m_removedPlace(removedPlace), m_before(before), m_after(after) {}

    void UndoRecord::undo(TextEditor *editor) {
        if (!m_addedText.empty()) {
            editor->m_lines.deleteRange({m_addedPlace, m_addedPlace + m_addedText});
        }

        if (!m_removedText.empty()) {
            // insertTextAt  may modify the place.
            auto removedPlace = m_removedPlace;
            editor->m_lines.insertTextAt(removedPlace, m_removedText, false);
        }

        editor->m_lines.m_state = m_before;
        editor->m_lines.ensureCursorVisible();
    }

    void UndoRecord::redo(TextEditor *editor) {
        if (!m_removedText.empty()) {
            editor->m_lines.deleteRange({m_removedPlace, m_removedPlace + m_removedText});
        }

        if (!m_addedText.empty()) {
            // insertTextAt can modify the place.
            auto addedPlace = m_addedPlace;
            editor->m_lines.insertTextAt(addedPlace, m_addedText);
        }

        editor->m_lines.m_state = m_after;
        editor->m_lines.ensureCursorVisible();
    }

    void UndoRecord::clear() {
        m_addedText.clear();
        m_removedText.clear();
        m_addedPlace = Coordinates();
        m_removedPlace = Coordinates();
        m_before = EditorState();
        m_after = EditorState();
    }

    void UndoAction::undo(TextEditor *editor) {
        for (auto &record : m_undoRecords | std::views::reverse)
            record.undo(editor);
    }

    void UndoAction::redo(TextEditor *editor) {
        for (auto &record : m_undoRecords)
            record.redo(editor);
    }

    void Lines::refreshSearchResults() {
        std::string findWord = m_findReplaceHandler.getFindWord();
        if (!findWord.empty()) {
            m_findReplaceHandler.findAllMatches();
        }
    }
}
