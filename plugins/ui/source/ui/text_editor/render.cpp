#include "imgui.h"
#include "imgui_internal.h"
#ifndef IMHEX_TESTS
#include "fonts/fonts.hpp"
#endif
#include "hex/ui/imgui_imhex_extensions.h"
#include <ui/text_editor.hpp>
#include <hex/helpers/scaling.hpp>
#include <wolv/utils/string.hpp>
#include <algorithm>
#include <ranges>


namespace hex::ui {
    TextEditor::Palette s_paletteBase   = TextEditor::getDarkPalette();
    using Ranges                        = TextEditor::Ranges;
    using Line                          = TextEditor::Line;
    using Lines                         = TextEditor::Lines;
    using FoldedLine                    = TextEditor::FoldedLine;
    using CodeFold                      = TextEditor::CodeFold;
    using MatchedDelimiter              = TextEditor::MatchedDelimiter;
    using FindReplaceHandler            = TextEditor::FindReplaceHandler;
    using ExcludedMatchesContainer      = TextEditor::ExcludedMatchesContainer;

    inline void TextUnformattedColored(const ImU32 &color, const char *text) {
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
    }

    inline void TextUnformattedColoredAt(const ImVec2 &pos, const ImU32 &color, const char *text) {
        ImGui::SetCursorScreenPos(pos);
        TextUnformattedColored(color, text);
    }

    inline float PrintWhiteSpacesAt(const ImVec2 &pos, i32 nChars) {
        const auto s = ImGui::GetFontSize();
        float spaceSize = ImGui::GetFont()->CalcTextSizeA(s, FLT_MAX, -1.0f, " ", nullptr, nullptr).x;
        float x = pos.x + spaceSize * 0.5f;
        const auto y = pos.y + s * 0.5f;
        auto drawList = ImGui::GetCurrentWindow()->DrawList;
        for (i32 i = 0; i < nChars; i++) {
            drawList->AddCircleFilled(ImVec2(x,y), 1.5f, 0x80808080, 4);
            x = x + spaceSize;
        }
        return x;
    }

    inline float PrintTabAt(const ImVec2 &pos, i32 nChars) {
        const auto s = ImGui::GetFontSize();
        float spaceSize = ImGui::GetFont()->CalcTextSizeA(s, FLT_MAX, -1.0f, " ", nullptr, nullptr).x;
        ImVec2 p1 = {pos.x - 2_scaled, pos.y + s * 0.5f};
        ImVec2 p2 = p1 + ImVec2(nChars * spaceSize - 2_scaled, 0);
        auto drawList = ImGui::GetCurrentWindow()->DrawList;

        drawList->AddLine(p1, p2, 0x80808080, 1.0f);

        return p2.x;
    }

    void Line::print(i32 lineIndex, i32 maxLineIndex, std::optional<ImVec2> position) {
        u32 idx = 0;
        std::string lineNumberStr = std::to_string(lineIndex + 1);
        auto padding = std::string(std::to_string(maxLineIndex + 1).size() - lineNumberStr.size(),' ');
        lineNumberStr = " " + lineNumberStr + padding + " ";
        auto drawList = ImGui::GetCurrentWindow()->DrawList;
        auto p_min = ImGui::GetCursorScreenPos();
        ImVec2 p_max;
        p_max.x = ImGui::GetCursorScreenPos().x + ImGui::CalcTextSize(lineNumberStr.c_str()).x;
        p_max.y = ImGui::GetCursorScreenPos().y + ImGui::GetTextLineHeightWithSpacing();
        auto u32Color = ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_MenuBarBg]);
        drawList->AddRectFilled(p_min,p_max,u32Color);
        ImVec2 p1;
        p1.x = p_max.x;
        p1.y = ImGui::GetCursorScreenPos().y;
        auto p2 = p_max;
        u32Color = ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_Border]);
        drawList->AddLine(p1,p2,u32Color);
        if (position.has_value()) {
            TextUnformattedColoredAt(*position, TextEditor::s_palette[(i32) PaletteIndex::LineNumber], (lineNumberStr + " ").c_str());
            position->x += ImGui::CalcTextSize(lineNumberStr.c_str()).x;
        } else {
            TextUnformattedColored(TextEditor::s_palette[(i32) PaletteIndex::LineNumber], (lineNumberStr + " ").c_str());
            ImGui::SameLine();
        }
        while (idx < m_chars.size()) {
            u8 color =  idx < m_colors.size() ? (u8) m_colors[idx] : 0;
            auto colorIdx = m_colors.find_first_not_of((char) color, idx);
            u32 wordSize;
            if (colorIdx == std::string::npos)
                 wordSize = m_colors.size() - idx;
            else
                wordSize = colorIdx - idx;
            if (position.has_value()) {
                TextUnformattedColoredAt(*position, TextEditor::s_palette[color], substr(idx, wordSize).c_str());
                position->x += ImGui::CalcTextSize(substr(idx, wordSize).c_str()).x;
            } else {
                TextUnformattedColored(TextEditor::s_palette[color], substr(idx, wordSize).c_str());
                ImGui::SameLine();
            }
            idx += wordSize;
            if (wordSize == 0 && !m_colorized)
                break;
            else if (wordSize == 0)
                idx++;
        }
    }

    void TextEditor::setTopMarginChanged(i32 newMargin) {
        m_newTopMargin = newMargin;
        m_topMarginChanged = true;
    }

    void TextEditor::clearErrorMarkers() {
        m_lines.clearErrorMarkers();
    }

    void Lines::clearErrorMarkers() {
        m_errorMarkers.clear();
        m_errorHoverBoxes.clear();
    }

    void Lines::clearCodeFolds() {
        m_codeFolds.clear();
        m_codeBlocks.m_blocks.clear();
    }

    void Lines::clearActionables() {
        clearErrorMarkers();
        clearGotoBoxes();
        clearCursorBoxes();
    }

    ImVec2 TextEditor::underWavesAt(ImVec2 pos, i32 nChars, ImColor color, const ImVec2 &size_arg) {
        ImGui::GetStyle().AntiAliasedLines = false;
        ImGuiWindow *window = ImGui::GetCurrentWindow();
        window->DC.CursorPos = pos;
        const ImVec2 label_size = ImGui::CalcTextSize("W", nullptr, true);
        ImVec2 size = ImGui::CalcItemSize(size_arg, label_size.x, label_size.y);
        float lineWidth = size.x / 3.0f + 0.5f;
        constexpr i32 segmentEndCount = 4;
        constexpr i32 segmentCount = segmentEndCount - 1;
        constexpr float signMultiplier = -1.0f;
        ImVec2 segment[segmentEndCount];

        for (i32 i = 0; i < nChars; i++) {
            pos = window->DC.CursorPos;
            float lineY = pos.y + size.y;
            auto sign = signMultiplier;
            for (i32 j = 0; j < segmentEndCount; j++) {
                sign *= signMultiplier;
                segment[j] = ImVec2(pos.x + j * lineWidth, lineY + sign * lineWidth / 2.0f);
            }

            for (i32 j = 0; j < segmentCount; j++) {
                ImGui::GetWindowDrawList()->AddLine(segment[j], segment[j + 1], ImU32(color), 0.4f);
            }

            window->DC.CursorPos = ImVec2(pos.x + size.x, pos.y);
        }
        auto result = window->DC.CursorPos;
        result.y += size.y;
        return result;
    }

    void TextEditor::strikeLineAt(ImVec2 pos, float width, ImColor color) {
        ImGui::GetStyle().AntiAliasedLines = false;
        ImGui::GetWindowDrawList()->AddLine(pos, ImVec2(pos.x + width, pos.y), ImU32(color), 0.8f);
    }

    void FindReplaceHandler::setEnableDraw(bool enable) {
        m_enableDraw = enable;
    }

    void FindReplaceHandler::drawCurrent(ImVec2 contentSize) {
        if (m_matches.empty() || !m_enableDraw)
            return;

        auto M = m_matches.size();
        if (m_currentIndex < -M || m_currentIndex >= M)
            m_currentIndex = m_currentIndex % M;
        if (m_currentIndex < 0)
            m_currentIndex += M;
        auto byteIndex = m_matches[m_currentIndex].byteIndex;
        auto length = m_matches[m_currentIndex].length;
        auto selection = m_lines->selectionIndexCoords(byteIndex, length);
        auto lineStart = selection.m_start.m_line;
        auto lineEnd = selection.m_end.m_line;
        for (i32 lineIndex = lineStart; lineIndex <= lineEnd; lineIndex++) {
            m_lines->drawSelectedText(selection, lineIndex, contentSize, [this](ImVec2 lineStartScreenPos, Interval selectionXInterval) {
                // Draw a white rectangle around the selection
                ImVec2 pos = ImVec2(lineStartScreenPos.x + selectionXInterval.m_start, lineStartScreenPos.y);
                ImVec2 size = ImVec2(selectionXInterval.m_end - selectionXInterval.m_start, m_lines->m_charAdvance.y);
                ImGui::GetWindowDrawList()->AddRect(pos, pos + size, ImGui::GetColorU32(ImGuiCol_Text));
            });
        }
    }

    void ExcludedMatchesContainer::setEnableDraw(bool enable) {
        m_enableDraw = enable;
        if (!enable)
            m_entries.clear();
    }

    void ExcludedMatchesContainer::draw(Lines *lines, ImVec2 contentSize) {
        if (m_entries.empty())
            return;
        if (m_enableDraw) {
            for (auto &entry: m_entries) {
                auto selection = lines->selectionIndexCoords(entry.byteIndex, entry.length);
                auto lineStart = selection.m_start.m_line;
                auto lineEnd = selection.m_end.m_line;
                for (i32 lineIndex = lineStart; lineIndex <= lineEnd; lineIndex++) {
                    lines->drawSelectedText(selection, lineIndex, contentSize, [lines](ImVec2 lineStartScreenPos, Interval selectionXInterval) {
                        ImVec2 pos = ImVec2(lineStartScreenPos.x + selectionXInterval.m_start, lineStartScreenPos.y + lines->m_charAdvance.y / 2);
                        TextEditor::strikeLineAt(pos, selectionXInterval.m_end - selectionXInterval.m_start, ImGui::GetColorU32(ImGuiCol_Text));
                    });
                }
            }
        }
    }

    void Lines::drawSelectedText(Range selection, i32 lineIndex, ImVec2 contentSize, std::function<void(ImVec2 startScreePos, Interval selectionScreenPos)> drawFunction) {
        if (lineIndexToRow(lineIndex) >= m_topRow && lineIndexToRow(lineIndex) <= getMaxDisplayedRow()) {
            auto row = lineIndexToRow(lineIndex);
            auto lineStartScreenPos = getLineStartScreenPos(0,row);
            Range lineCoords;
            if (isMultiLineRow(row)) {
                lineCoords.m_start = lineCoordinates(m_foldedLines.at(row).m_full.m_start.m_line, 0);
                lineCoords.m_end = lineCoordinates(m_foldedLines.at(row).m_full.m_end.m_line, -1);
            } else {
                lineCoords = Range(lineCoordinates(lineIndex, 0), lineCoordinates(lineIndex, -1));
            }

            if (selection.m_start <= lineCoords.m_end && selection.m_end > lineCoords.m_start) {
                Interval selectionXInterval;
                selectionXInterval.m_start = textDistanceToLineStart(unfoldedToFoldedCoords(std::max(selection.m_start, lineCoords.m_start)));
                if (lineCoords.m_end < selection.m_end)
                    selectionXInterval.m_end = m_lineNumberFieldWidth + contentSize.x - (m_hasVertScroll ? ImGuiStyle().ScrollbarSize : 0) - 3;
                else
                    selectionXInterval.m_end = textDistanceToLineStart(unfoldedToFoldedCoords(std::min(selection.m_end, lineCoords.m_end)));

                if (selectionXInterval.m_start < selectionXInterval.m_end) {
                    drawFunction(lineStartScreenPos, selectionXInterval);
                }
            }
        }
    }

    void Lines::setTabSize(i32 value) {
        updateLeadingLineSpaces(m_tabSize, value);
        m_tabSize = std::max(0, std::min(32, value));
        if (m_useSpacesForTabs)
            useSpacesForIndentation();
        else
            useTabsForIndentation();
    }

    void Lines::updateLeadingLineSpaces(i32 oldTabSize, i32 newTabSize) {
        if (oldTabSize == newTabSize)
            return;
        updateLineInfo();
        for (u32 i = 0; i < m_leadingLineSpaces.size(); i++) {
            auto &leadingSpaces = m_leadingLineSpaces[i];
            if (leadingSpaces >= oldTabSize) {
                auto remainder = leadingSpaces % oldTabSize;
                auto tabCount = (leadingSpaces - remainder) / oldTabSize;
                auto newLeadingSpaces = tabCount * newTabSize + remainder;
                auto &line = m_unfoldedLines[i];
                if (newLeadingSpaces > leadingSpaces) {
                    line.insert(line.begin(), std::string(newLeadingSpaces - leadingSpaces, ' '));
                    line.m_colorized = false;
                } else if (newLeadingSpaces < leadingSpaces) {
                    line.erase(line.begin(), leadingSpaces - newLeadingSpaces);
                    line.m_colorized = false;
                }
                leadingSpaces = newLeadingSpaces;
            }
        }
    }

    float TextEditor::getPageSize() const {
        return m_lines.m_numberOfLinesDisplayed;
    }

    bool Lines::isEndOfLine()  {
        return isEndOfLine(m_state.m_cursorPosition);
    }

    bool Lines::isStartOfLine() const {
        return m_state.m_cursorPosition.m_column == 0;
    }

    bool Line::isEndOfLine(i32 column) {
        return column >= maxColumn();
    }

    bool Line::inString(u32 &columnIndex) const {
        if (columnIndex > size() || size() == 0)
            return false;
        if (columnIndex == size() && columnIndex > 0)
            columnIndex--;
        return (m_colors[columnIndex] == (char) PaletteIndex::StringLiteral);
    }

    bool Line::inCommentOrString(u32 &columnIndex, bool onSameLine) const {
        return inComment(columnIndex, onSameLine) || inString(columnIndex);
    }

    bool Line::inComment(u32 &columnIndex, bool onSameLine) const {
        if (columnIndex > size() || size() == 0)
            return false;
        if (columnIndex == size() && columnIndex > 0)
            columnIndex--;
        Flags flag(m_flags[columnIndex]);
        if (onSameLine)
            return (flag.m_tabCommentDirectiveFlags.isComment());
        if (flag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::BlockComment) {
            return m_chars.substr(columnIndex, 2) != "*/";
        }
        return false;
    }

    bool Lines::inCommentOrString(Coordinates &coordinates) {
        if (coordinates.m_line >= size())
            return false;
        auto &line = m_unfoldedLines[coordinates.m_line];
        if (line.empty()) {
            for (i32 i = coordinates.m_line - 1; i >= 0; i--) {
                auto &previousLine = m_unfoldedLines[i];
                if (previousLine.size() < 2)
                    continue;
                u32 columnIndex = previousLine.size() - 2;
                if (previousLine.inCommentOrString(columnIndex, false)) {
                    coordinates.m_line = i;
                    coordinates.m_column = columnIndex;
                    return true;
                } else
                    return false;
            }
            return false;
        }
        u32 columnIndex = coordinates.m_column;
        if (line.inCommentOrString(columnIndex, true)) {
            coordinates.m_column = columnIndex;
            return true;

        }
        return false;
    }


    bool Lines::isEndOfLine(const Coordinates &coordinates) {
        if (coordinates.m_line < size())
            return m_unfoldedLines[coordinates.m_line].isEndOfLine(coordinates.m_column);

        return true;
    }

    bool Lines::isEndOfFile(const Coordinates &coordinates) {
        if (coordinates.m_line < size())
            return isLastLine(coordinates.m_line) && isEndOfLine(coordinates);

        return true;
    }

    bool Lines::isLastLine() {
        return isLastLine(m_state.m_cursorPosition.m_line);
    }

    bool Lines::isLastLine(i32 lineIndex) {
        auto row = lineIndexToRow(lineIndex);
        return row == getMaxDisplayedRow();
    }

    void Lines::setFirstRow() {
        if (!m_withinRender) {
            m_setTopRow = true;
            return;
        } else {
            m_setTopRow = false;
            ImGui::SetScrollY(m_topRowToSet * m_charAdvance.y);
        }
    }

    float Lines::getMaxDisplayedRow() {
        auto maxRow = getGlobalRowMax();
        if (maxRow - m_topRow <= m_numberOfLinesDisplayed)
            return maxRow;
        return m_topRow + m_numberOfLinesDisplayed - 1;
    }

    float Lines::getGlobalRowMax() {
        float maxRow = size() - 1.0f;
        if (m_codeFoldsDisabled || m_foldedLines.empty() || m_codeBlocks.m_blocks.empty())
            return std::floor(maxRow);

        if (m_globalRowMaxChanged) {
            Ranges spanningIntervals;
            auto codeBlocksEnd = std::prev(m_codeBlocks.m_blocks.end());

            for (auto block1 = m_codeBlocks.m_blocks.begin(); block1 != codeBlocksEnd; ++block1) {
                auto block2 = std::next(block1);
                while (block2 != codeBlocksEnd && (!block2->contains(*block1) || (m_codeBlocks.m_state.contains(*block2) && m_codeBlocks.m_state[*block2]))) {
                    ++block2;
                }
                if (block2 == codeBlocksEnd)
                    spanningIntervals.push_back(*block1);
            }

            for (auto block: spanningIntervals) {
                if (m_codeBlocks.m_state.contains(block) && !m_codeBlocks.m_state[block]) {
                    if ((block.m_end.m_line - block.m_start.m_line - 1) < maxRow) {
                        maxRow -= ((block.m_end.m_line - block.m_start.m_line));
                    } else
                        break;
                } else
                    m_codeBlocks.m_state[block] = true;
            }
            m_cachedGlobalRowMax = std::floor(maxRow);
            m_globalRowMaxChanged = false;
        }
        return m_cachedGlobalRowMax;
    }

    float TextEditor::getMaxLineNumber() {
        float maxLineNumber = std::min(m_lines.size() - 2.0f, m_lines.m_topRow + m_lines.m_numberOfLinesDisplayed);

        if (maxLineNumber == m_lines.size() - 2.0f || m_lines.m_codeBlocks.m_blocks.empty())
            return std::floor(maxLineNumber + 1.0f);
        float currentLineNumber = m_topLineNumber;
        for (auto range: m_lines.m_codeBlocks.m_blocks) {

            if (m_lines.m_codeBlocks.m_state.contains(range) && !m_lines.m_codeBlocks.m_state[range]) {

                if ((range.m_start.m_line - currentLineNumber) < maxLineNumber)
                    maxLineNumber += ((range.m_end.m_line - range.m_start.m_line));
                else
                    break;
            } else
                m_lines.m_codeBlocks.m_state[range] = true;
           currentLineNumber = range.m_end.m_line + 1;
        }
        return maxLineNumber + 1.0f;
    }

    float TextEditor::getTopLineNumber() {
        float result = m_lines.m_topRow;
        for (auto interval: m_lines.m_codeBlocks.m_blocks) {

            if (interval.m_start.m_line > result)
                break;
            if (m_lines.m_codeBlocks.m_state.contains(interval) && !m_lines.m_codeBlocks.m_state[interval])
                result += (interval.m_end.m_line- interval.m_start.m_line);
            else
                m_lines.m_codeBlocks.m_state[interval] = true;
        }
        return result;
    }

    void TextEditor::render(const char *title, const ImVec2 &size, bool border) {
        m_lines.m_title = title;
        if (m_lines.m_unfoldedLines.capacity() < 2u * m_lines.size())
            m_lines.m_unfoldedLines.reserve(2 * m_lines.size());

        auto scrollBg = ImGui::GetStyleColorVec4(ImGuiCol_ScrollbarBg);
        scrollBg.w = 0.0f;
        auto scrollBarSize = ImGui::GetStyle().ScrollbarSize;

        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImGui::ColorConvertFloat4ToU32(scrollBg));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, scrollBarSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

        m_lines.m_lineNumbersStartPos = ImGui::GetCursorScreenPos();
        if (m_showLineNumbers) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyle().Colors[ImGuiCol_MenuBarBg]);
            std::string lineNumberStr = std::to_string(m_lines.size()) + " ";
            m_lines.m_lineNumberFieldWidth = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, lineNumberStr.c_str(),nullptr, nullptr).x + 2 * m_lines.m_charAdvance.x;
            ImGui::SetNextWindowPos(m_lines.m_lineNumbersStartPos);
            ImGui::SetCursorScreenPos(m_lines.m_lineNumbersStartPos);
            auto lineNumberSize = ImVec2(m_lines.m_lineNumberFieldWidth, size.y);
            if (!m_lines.m_ignoreImGuiChild) {
                ImGui::BeginChild("##lineNumbers", lineNumberSize, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                ImGui::EndChild();
            }
            ImGui::PopStyleColor();
        } else
            m_lines.m_lineNumberFieldWidth = 0;

        ImVec2 textEditorSize = size;
        textEditorSize.x -= m_lines.m_lineNumberFieldWidth;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(s_palette[(i32) PaletteIndex::Background]));
        m_scrollY = m_lines.size() > 1;
        m_scrollX = m_longestDrawnLineLength * m_lines.m_charAdvance.x >= textEditorSize.x - (m_scrollY ? ImGui::GetStyle().ScrollbarSize : 0.0f);
        m_lines.m_hasHorizScroll = m_scrollX;
        m_lines.m_hasVertScroll = m_scrollY;
        ImGui::SetCursorScreenPos(ImVec2(m_lines.m_lineNumbersStartPos.x + m_lines.m_lineNumberFieldWidth, m_lines.m_lineNumbersStartPos.y));
        ImGuiChildFlags childFlags = border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None;
        ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove;
        if (!m_lines.m_ignoreImGuiChild)
            ImGui::BeginChild(title, textEditorSize, childFlags, windowFlags);

        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        if (m_handleKeyboardInputs)
            handleKeyboardInputs();

        if (m_handleMouseInputs)
            handleMouseInputs();

        m_lines.setFlags();
        renderText(textEditorSize);

        auto window = ImGui::GetCurrentWindow();
        window->ScrollbarSizes = ImVec2(scrollBarSize * m_scrollX, scrollBarSize * m_scrollY);
        ImGui::GetCurrentWindowRead()->ScrollbarSizes = ImVec2(scrollBarSize * m_scrollY, scrollBarSize * m_scrollX);
        if (m_scrollY) {
            ImGui::GetCurrentWindow()->ScrollbarY = true;
            ImGui::Scrollbar(ImGuiAxis_Y);
            ImGui::GetCurrentWindow()->ScrollbarY = false;
        }
        if (m_scrollX) {
            ImGui::GetCurrentWindow()->ScrollbarX = true;
            ImGui::Scrollbar(ImGuiAxis_X);
            ImGui::GetCurrentWindow()->ScrollbarX = false;
        }

        if (!m_lines.m_ignoreImGuiChild)
            ImGui::EndChild();

        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();

        ImGui::SetCursorScreenPos(ImVec2(m_lines.m_lineNumbersStartPos.x, m_lines.m_lineNumbersStartPos.y + size.y - 1));
        ImGui::Dummy({});
    }

    void Lines::ensureSelectionNotFolded() {
        auto selectionStart = m_state.m_selection.m_start;
        auto selectionEnd = m_state.m_selection.m_end;
        auto foldedSelectionStart = unfoldedToFoldedCoords(selectionStart);
        auto foldedSelectionEnd = unfoldedToFoldedCoords(selectionEnd);
        for (auto &foldedLine: m_foldedLines) {
            auto blockCount = foldedLine.second.m_blocks.size();
            for (u32 i = 0; i < blockCount; i++) {
                auto ellipsisIndex = foldedLine.second.m_ellipsisIndices[i];
                Range ellipsisRange = Range(
                    Coordinates(rowToLineIndex(foldedLine.first), ellipsisIndex),
                    Coordinates(rowToLineIndex(foldedLine.first), ellipsisIndex + 3)
                );
                if (Range(foldedSelectionStart,foldedSelectionEnd).overlaps(ellipsisRange))
                    openCodeFold(foldedLine.second.m_blocks[i]);

            }
        }
    }

    void Lines::ensureCursorVisible() {
        auto pos = lineCoordinates(m_state.m_cursorPosition);
        auto row = lineIndexToRow(pos.m_line);

        if (m_unfoldIfNeeded && m_foldedLines.contains(row) && !m_codeFoldsDisabled) {
            auto foldedLine = m_foldedLines.at(row);
            auto foldedCoords = unfoldedToFoldedCoords(pos);
            auto blockCount = foldedLine.m_blocks.size();
            for (u32 i = 0; i < blockCount; i++) {
                if (foldedCoords.m_column >= foldedLine.m_ellipsisIndices[i] && foldedCoords.m_column <= foldedLine.m_ellipsisIndices[i] + 3) {
                    openCodeFold(m_foldedLines.at(row).m_blocks[i]);
                    break;
                }
            }
        }
        m_unfoldIfNeeded = false;


        if (!m_withinRender) {
            m_scrollToCursor = true;
            return;
        }

        float scrollX = ImGui::GetScrollX();
        float scrollY = ImGui::GetScrollY();

        ImGuiContext &g = *GImGui;
        if ( g.CurrentWindow->ScrollTarget.y != FLT_MAX && g.CurrentWindow->ScrollTarget.y != scrollY) {
            ImGui::SetScrollY(g.CurrentWindow->ScrollTarget.y);
            m_scrollToCursor = true;
            return;
        }

        float height = ImGui::GetWindowHeight() - m_topMargin  - (m_hasHorizScroll ? ImGui::GetStyle().ScrollbarSize : 0.0f);
        float width  = ImGui::GetWindowWidth() - m_leftMargin - (m_hasVertScroll ? ImGui::GetStyle().ScrollbarSize : 0.0f);

        float topRow = (m_topMargin > scrollY ? m_topMargin - scrollY : scrollY) / m_charAdvance.y;
        float bottomRow = topRow + height / m_charAdvance.y - 1.0f;

        float leftColumnIndex = scrollX / m_charAdvance.x;
        float rightColumnIndex = (scrollX + width) / m_charAdvance.x - 1.0f;

        pos = lineCoordinates(unfoldedToFoldedCoords(m_state.m_cursorPosition));

        float posColumnIndex = textDistanceToLineStart(pos) / m_charAdvance.x;
        float posRow = lineIndexToRow(pos.m_line);
        bool scrollToCursorX = true;
        bool scrollToCursorY = true;

        if ((bottomRow - topRow >= 2 && posRow >= topRow + 1 && posRow <= bottomRow - 1) || (bottomRow-topRow < 2 && posRow == topRow) ||
            (posRow == topRow && (topRow == 0 || (topRow == getGlobalRowMax()  && scrollY == ImGui::GetScrollMaxY()))))
            scrollToCursorY = false;

        if ((posColumnIndex == 0 && leftColumnIndex == 0) || ((posColumnIndex >= leftColumnIndex + 1) && (posColumnIndex <= rightColumnIndex - 1)))
            scrollToCursorX = false;

        if ((!scrollToCursorX && !scrollToCursorY && m_oldTopMargin == m_topMargin) || pos.m_line < 0) {
            m_scrollToCursor = false;
            return;
        }

        bool scrollToCursor = false;

        if (scrollToCursorY) {
            if (bottomRow - topRow < 2) {
                ImGui::SetScrollY(posRow * m_charAdvance.y);
                scrollToCursor = true;
            } else {
                if (posRow < topRow + 1) {
                    ImGui::SetScrollY((posRow - 1) * m_charAdvance.y);
                    scrollToCursor = true;
                }

                i64 bottom = (i64) (bottomRow * m_charAdvance.y);
                if (posRow > bottomRow - 1 && posRow <= bottomRow) {
                    ImGui::SetScrollY(scrollY + m_charAdvance.y - (bottom % (i64) m_charAdvance.y));
                    scrollToCursor = true;
                } else if (posRow > bottomRow - 1) {
                    ImGui::SetScrollY(std::max(0.0f, (posRow - bottomRow + topRow + 1) * m_charAdvance.y));
                    scrollToCursor = true;
                }
            }
        }
        if (scrollToCursorX) {
            if (posColumnIndex < leftColumnIndex + 1) {
                ImGui::SetScrollX(std::max(0.0f, (posColumnIndex - 1) * m_charAdvance.x));
                scrollToCursor = true;
            }

            i64 right = (i64) (rightColumnIndex * m_charAdvance.x);
            if (posColumnIndex > rightColumnIndex - 1 && posColumnIndex <= rightColumnIndex) {
                ImGui::SetScrollX(scrollX + (m_charAdvance.x - (right % (i64) m_charAdvance.x)));
                scrollToCursor = true;
            } else if (posColumnIndex > rightColumnIndex - 1) {
                ImGui::SetScrollX(std::max(0.0f, (posColumnIndex - rightColumnIndex + leftColumnIndex + 1) * m_charAdvance.x));
                scrollToCursor = true;
            }
        }
        m_scrollToCursor = scrollToCursor;
        m_oldTopMargin = m_topMargin;
    }

    float TextEditor::screenPosToRow(const ImVec2 &position) const {
        if (position.y < m_lines.m_cursorScreenPosition.y + m_lines.m_topMargin)
            return -1.0f;
        return (position.y - m_lines.m_cursorScreenPosition.y - m_lines.m_topMargin) / m_lines.m_charAdvance.y;
    }

    float TextEditor::rowToLineIndex(i32 row) {
        return m_lines.rowToLineIndex(row);
    }

    float TextEditor::lineIndexToRow(i32 lineIndex) {
        return m_lines.lineIndexToRow(lineIndex);
    }

    float Lines::rowToLineIndex(i32 row) {
        if (m_codeFoldsDisabled || m_foldedLines.empty() || m_rowToLineIndex.empty())
            return row;
        if (m_rowToLineIndex.contains(row))
            return m_rowToLineIndex.at(row);
        return -1.0f;
    }

    float Lines::lineIndexToRow(i32 lineIndex) {
        if (m_codeFoldsDisabled || m_foldedLines.empty() || m_lineIndexToRow.empty())
            return lineIndex;
        if (m_lineIndexToRow.contains(lineIndex))
            return m_lineIndexToRow.at(lineIndex);
        return -1.0f;
    }

    void Lines::resetCursorBlinkTime() {
        m_startTime = ImGui::GetTime() * 1000 - s_cursorBlinkOnTime;
    }

    bool TextEditor::CodeFold::trigger() {
        if (m_lines == nullptr)
            return false;
        m_lines->m_codeFoldHighlighted = InvalidRange;
        if (!isOpen() && startHovered()) {
            m_lines->m_codeFoldHighlighted = m_block;
            m_codeFoldStartCursorBox.callback();
        } else {
            auto &rowFoldSymbols = m_lines->m_rowToFoldSymbol;
            auto row = m_lines->lineIndexToRow(m_block.m_end.m_line);
            if (isOpen() && endHovered() && rowFoldSymbols.contains(row) && rowFoldSymbols[row] != FoldSymbol::Square) {
                m_lines->m_codeFoldHighlighted = m_block;
                m_codeFoldEndCursorBox.callback();
            }
            row = m_lines->lineIndexToRow(m_block.m_start.m_line);
            if (startHovered() && rowFoldSymbols.contains(row) && rowFoldSymbols[row] != FoldSymbol::Square) {
                m_lines->m_codeFoldHighlighted = m_block;
                m_codeFoldStartCursorBox.callback();
            }
        }

        bool result = TextEditor::ActionableBox::trigger();
        if (isOpen())
            result = result || m_codeFoldEndActionBox.trigger();
        return result && ImGui::IsMouseClicked(0);
    }

    ImVec2 TextEditor::coordsToScreen(Coordinates coordinates) {
        return m_lines.foldedCoordsToScreen(coordinates);
    }

    ImVec2 Lines::foldedCoordsToScreen(Coordinates coordinates) {
        ImVec2 lineStartScreenPos = getLineStartScreenPos(0, lineIndexToRow(coordinates.m_line));
        auto line = (*this)[coordinates.m_line];
        auto text = line.m_chars.substr(0, line.indexColumn(coordinates.m_column));
        return lineStartScreenPos + ImVec2(line.stringTextSize(text), 0);
    }

    void Lines::initializeLineInfo(u32 size) {
        m_lineIndexToScreen.clear();
        m_leadingLineSpaces.clear();
        m_leadingLineSpaces.resize(size, 0);
    }
    void Lines::appendLineInfo() {
        auto lineIndex = m_lineIndexToScreen.size();
        m_lineIndexToScreen[lineIndex] = foldedCoordsToScreen(lineCoordinates(lineIndex, 0));
        m_leadingLineSpaces[lineIndex] = leadingSpacesCount(lineCoordinates(lineIndex, 0));
    }

    void Lines::updateLineInfo() {
        m_lineIndexToScreen.clear();
        m_leadingLineSpaces.clear();
        m_leadingLineSpaces.resize(size(), 0);
        for (i32 i = 0; i < size(); i++) {
            m_lineIndexToScreen[i] = foldedCoordsToScreen(lineCoordinates(i, 0));
            m_leadingLineSpaces[i] = leadingSpacesCount(lineCoordinates(i, 0));
        }
    }

    void Lines::initializeCodeFolds(std::string path) {

        m_codeFolds.clear();
        m_rowToFoldSymbol.clear();
        m_codeBlocks.m_startsLineMap.clear();
        m_codeBlocks.m_endsLineMap.clear();
        Ranges foldedLineBlocks;
        for (const auto& foldedLine : m_foldedLines) {
            auto keys = foldedLine.second.m_blocks;
            for (auto block : keys) {
                foldedLineBlocks.push_back(block);
            }
        }

        std::erase_if(m_codeBlocks.m_state, [this](const auto& entry) {
            auto index = m_codeBlocks.m_blocks.find(entry.first);
            return (index->m_start != entry.first.m_start || index->m_end != entry.first.m_end);
        });

        std::erase_if(m_codeBlocks.m_blocks, [](const auto& entry) {
            return (entry.m_start >= entry.m_end);
        });

        if (!m_codeBlocks.m_blocks.empty()) {
            if (m_useSavedFoldStatesRequested) {
                m_useSavedFoldStatesRequested = false;
                applyCodeFoldStates(path);
            }
        }

        for (auto block : m_codeBlocks.m_blocks) {
            if (!isBlockTerminated(block) || block == s_globalScope)
                continue;
            auto rowStart = lineIndexToRow(block.m_start.m_line);
            auto rowEnd = lineIndexToRow(block.m_end.m_line);

            if (!m_rowToFoldSymbol.contains(rowStart))
                m_rowToFoldSymbol[rowStart] = FoldSymbol::Down;
            m_rowToFoldSymbol[rowEnd] = FoldSymbol::Up;
            const ImRect &rect1 = getBoxForRow(rowStart);
            const ImRect &rect2 = getBoxForRow(rowEnd);

            CodeFold fold = CodeFold(this, block, rect1, rect2, m_maxY);
            m_codeFolds.insert({block,fold});

            if (!m_codeBlocks.m_starts.contains(block.m_start))
                m_codeBlocks.m_starts[block.m_start] = block.m_end;

            if (!m_codeBlocks.m_ends.contains(block.m_end))
                m_codeBlocks.m_ends[block.m_end] = block.m_start;
            m_codeBlocks.m_startsLineMap.insert(std::make_pair(block.m_start.m_line, block.m_start));
            m_codeBlocks.m_endsLineMap.insert(std::make_pair(block.m_end.m_line, block.m_end));
        }

        for (auto &[row, foldedLine]: m_foldedLines) {
            for (auto block = foldedLine.m_blocks.begin(); block != foldedLine.m_blocks.end(); block++) {
                auto index = m_codeBlocks.m_blocks.find(*block);
                if (index->m_start != block->m_start || index->m_end != block->m_end)
                    foldedLine.m_blocksToRemove.push_back(*block);
            }
        }

        updateLineInfo();

        if (!m_codeBlocks.m_blocks.empty()) {
             if (m_saveCodeFoldStateRequested) {
                m_saveCodeFoldStateRequested = false;
                saveCodeFoldStates(path);
            }
        }

        for (auto block : foldedLineBlocks) {
            if (m_codeFolds.contains(block))
                m_codeBlocks.m_state[block] = false;
        }

        m_foldedLines.clear();
        Ranges closedFolds = removeEmbeddedFolds();
        for (auto closedFold : closedFolds) {
            closeCodeFold(closedFold, false);
            auto row = lineIndexToRow(closedFold.m_start.m_line);
            m_rowToFoldSymbol[row] = FoldSymbol::Square;
        }

        removeCodeBlocks();
    }

    void Lines::setRowToLineIndexMap() {
        m_rowToLineIndex.clear();
        m_lineIndexToRow.clear();

        i32 lineIndex = 0;
        auto maxRow = getGlobalRowMax();
        if (maxRow < 0)
            return;

        for (u32 i = 0; i <= maxRow; i++) {

            if (m_codeBlocks.m_startsLineMap.contains(lineIndex)) {
                auto values = m_codeBlocks.m_startsLineMap.equal_range(lineIndex);
                for (auto value = values.first; value != values.second; value++) {
                    Range block(value->second, m_codeBlocks.m_starts[value->second]);

                    auto newBlock = block;

                    while (m_codeFolds.contains(newBlock) && !m_codeFolds[newBlock].isOpen() && m_codeBlocks.m_startsLineMap.contains(newBlock.m_end.m_line)) {
                        auto endLine = newBlock.m_end.m_line;

                        auto range = m_codeBlocks.m_startsLineMap.equal_range(endLine);
                        bool found = false;
                        for (auto it = range.first; it != range.second; ++it) {
                            Range testKey(it->second, m_codeBlocks.m_starts[it->second]);
                            if (m_codeFolds.contains(testKey) && !m_codeFolds[testKey].isOpen()) {
                                newBlock = testKey;
                                found = true;
                                break;
                            }
                        }
                        if (!found)
                            break;
                    }
                    if (!m_rowToLineIndex.contains(i)) {
                        m_rowToLineIndex[i] = block.m_start.m_line;
                        m_lineIndexToRow[block.m_start.m_line] = i;
                    }
                    if (!m_codeFolds[block].isOpen())
                        lineIndex = newBlock.m_end.m_line;
                }
            } else {
                if (!m_rowToLineIndex.contains(i)) {
                    m_rowToLineIndex[i] = lineIndex;
                    m_lineIndexToRow[lineIndex] = i;
                }
            }
            lineIndex += 1;
        }
        for (lineIndex = 1; lineIndex < size(); lineIndex++) {
           if (!m_lineIndexToRow.contains(lineIndex))
               m_lineIndexToRow[lineIndex] = m_lineIndexToRow[lineIndex - 1];
        }
    }

    bool Lines::updateCodeFolds() {

        bool triggered = false;
        std::map<Range, CodeFold> detectedFolds;
        for (auto block : m_codeBlocks.m_blocks | std::views::reverse) {
            if (!m_codeBlocks.m_ends.contains(block.m_end) || m_codeBlocks.m_ends[block.m_end] != block.m_start)
                continue;
            if (m_codeFolds[block].trigger())
                triggered = true;
            if (m_codeFolds[block].isDetected())
                detectedFolds.insert({block, m_codeFolds[block]});
        }
        if (detectedFolds.empty()) {
            m_codeFoldHighlighted = InvalidRange;
            return false;
        }
        auto detectedFoldRIter = detectedFolds.rbegin();
        while (detectedFoldRIter != detectedFolds.rend()) {
            if (!detectedFoldRIter->second.isOpen()) {
                m_codeFoldHighlighted = detectedFoldRIter->first;
                if (triggered) {
                    detectedFoldRIter->second.callback();
                    return true;
                }
            }
            detectedFoldRIter++;
        }
        auto firstDetectedFoldIter = detectedFolds.begin();
        auto lastDetectedFoldIter = std::prev(detectedFolds.end());
        if (lastDetectedFoldIter->second.endHovered()) {
            m_codeFoldHighlighted = lastDetectedFoldIter->first;
            if (triggered) {
                lastDetectedFoldIter->second.callback();
                return true;
            }
        } else {
            m_codeFoldHighlighted = firstDetectedFoldIter->first;
            if (triggered) {
                firstDetectedFoldIter->second.callback();
                return true;
            }
        }
        return false;
    }

    Ranges Lines::removeEmbeddedFolds() {
        Ranges closedFolds;
        for (auto block : m_codeBlocks.m_blocks) {
            if (!m_codeBlocks.m_ends.contains(block.m_end) || m_codeBlocks.m_ends[block.m_end] != block.m_start)
                continue;
            if (m_codeBlocks.m_state.contains(block) && !m_codeBlocks.m_state[block]) {
                bool replace = false;
                Ranges blocksToErase;
                for (auto closedFold : closedFolds) {
                    if (block.contains(closedFold)) {
                        replace = true;
                        blocksToErase.push_back(closedFold);
                    }
                }
                if (replace) {
                    closedFolds.erase(std::remove_if(closedFolds.begin(), closedFolds.end(),[&blocksToErase](const Range &interval) {
                        return std::find(blocksToErase.begin(), blocksToErase.end(), interval) != blocksToErase.end();
                    }), closedFolds.end());
                }
                closedFolds.push_back(block);
                blocksToErase.clear();
            }
        }
        return closedFolds;
    }

    void Lines::getRowSegments() {
        m_rowToFoldSegments.clear();
        m_multiLinesToRow.clear();
        m_rowCodeFoldTooltips.clear();
        Ranges closedFolds = removeEmbeddedFolds();

        for (auto block : closedFolds) {
            auto row = lineIndexToRow(block.m_start.m_line);
            if (m_rowToFoldSegments.contains(row) || !m_foldedLines.contains(row))
                continue;
            for (i32 i = block.m_start.m_line; i < block.m_end.m_line; i++)
                m_multiLinesToRow[i] = row;
            auto lineIndex = rowToLineIndex(row);
            auto foldedLine = m_foldedLines.at(row);
            i32 count = foldedLine.m_blocks.size();
            if (count == 0)
                continue;
            for (i32 i = 0; i < count; i++) {
                Interval sgm = {foldedLine.m_foldedSegments[2 * i].m_column, foldedLine.m_foldedSegments[2 * i + 1].m_column};
                m_rowToFoldSegments[row].emplace_back(foldedLine.m_blocks[i].m_start, indexScreenPosition(lineIndex, sgm));
                ImVec2 ellipsisStartPos = indexCoordsToScreen(lineCoordinates(lineIndex, foldedLine.m_ellipsisIndices[i]));
                m_rowCodeFoldTooltips[row].emplace_back(this, foldedLine.m_blocks[i], ImRect(ellipsisStartPos, ellipsisStartPos + ImVec2(Ellipsis.lineTextSize(), m_charAdvance.y)), m_maxY);
            }
            Interval sgm = {foldedLine.m_foldedSegments[2 * count].m_column, foldedLine.m_foldedSegments[2 * count + 1].m_column};
            m_rowToFoldSegments[row].emplace_back(foldedLine.m_blocks[count - 1].m_end, indexScreenPosition(lineIndex, sgm));
        }
    }

    TextEditor::Interval Lines::indexScreenPosition(i32 lineIndex, Interval stringIndices) {
        return Interval( lineIndexToScreen(lineIndex, stringIndices));
    }

     ImVec2 Line::intervalToScreen(Interval stringIndices) const {
        return {(float) textSize(stringIndices.m_start), (float) textSize(stringIndices.m_end)};
    }

    ImVec2 Lines::lineIndexToScreen(i32 lineIndex, Interval stringIndices) {
        auto &line = (*this)[lineIndex];
        auto startPos = m_lineIndexToScreen[lineIndex].x;
        auto increments = line.intervalToScreen(stringIndices);
        return {startPos + increments.x, startPos + increments.y};
    }

    ImVec2 Lines::indexCoordsToScreen(Coordinates indexCoords) {
       return foldedCoordsToScreen(lineIndexCoords(indexCoords.m_line + 1, indexCoords.m_column));
    }

    bool TextEditor::CodeFoldTooltip::trigger() {
        bool hovered = ActionableBox::trigger();

        if (hovered && ImGui::IsMouseClicked(0)) {
            if (m_lines == nullptr)
                return false;
            auto codeFoldBlocks = m_lines->m_codeBlocks.m_blocks;
            auto codeFoldState = m_lines->m_codeBlocks.m_state;
            Ranges blocksToOpen;
            auto block = codeFoldBlocks.begin();
            for (; block != codeFoldBlocks.end(); block++) {
                if (*block == m_block)
                    break;
            }
            blocksToOpen.push_back(*block);
            auto prevKey = block;
            block++;
            while (block->m_start == prevKey->m_end && codeFoldState.contains(*block) && !codeFoldState[*block]) {
                blocksToOpen.push_back(*block);
                prevKey = block;
                block++;
            }
            while (block != codeFoldBlocks.end()) {
                if (block->contains(m_block) && codeFoldState.contains(*block) && !codeFoldState[*block])
                    blocksToOpen.push_back(*block);
                block++;
            }
            for (auto openBlock : std::ranges::views::reverse(blocksToOpen))
                m_lines->openCodeFold(openBlock);

            return true;
        }

        return hovered;
    }

    void TextEditor::CodeFoldTooltip::callback()  {
        if (m_lines == nullptr)
            return;
        if (!Interval(0, m_lines->size()).contains(m_block.getSelectedLines()))
            return;

        i32 textWindowPixelWidth = m_lines->m_unfoldedLines[m_block.m_start.m_line].lineTextSize();
        for (auto lineIndex = m_block.m_start.m_line + 1; lineIndex <= m_block.m_end.m_line; lineIndex++)
            textWindowPixelWidth = std::max(textWindowPixelWidth, m_lines->m_unfoldedLines[lineIndex].lineTextSize());
        textWindowPixelWidth += m_lines->m_lineNumberFieldWidth;
        i32 textWindowPixelHeight = (m_block.m_end.m_line - m_block.m_start.m_line + 1) * m_lines->m_charAdvance.y;

        auto row = m_lines->lineIndexToRow(m_block.m_start.m_line);
        if (!m_lines->m_foldedLines.contains(row))
            return;
        ImRect popupRect;
        i32 blockIndex = 0;
        bool found = false;
        for (auto block :  m_lines->m_foldedLines[row].m_blocks) {
            if (block == m_block) {
                found = true;
                break;
            }
            blockIndex++;
        }
        if (!found)
            return;
        auto ellipsisIndex =  m_lines->m_foldedLines[row].m_ellipsisIndices[blockIndex] * m_lines->m_charAdvance.x;

        auto windowSize = ImGui::GetWindowSize();

        i32 popupWindowWidth;
        auto windowWidth = windowSize.x;
        if (textWindowPixelWidth > windowWidth - ellipsisIndex)
            popupWindowWidth = windowWidth - ellipsisIndex;
        else
            popupWindowWidth = textWindowPixelWidth;

        i32 popupWindowHeight, windowYPosition;
        auto windowHeight = windowSize.y;
        if (textWindowPixelHeight > windowHeight) {
            popupWindowHeight = windowHeight;
            auto topLineIndex = m_lines->rowToLineIndex(m_lines->m_topRow);
            windowYPosition = m_lines->m_lineIndexToScreen[topLineIndex].y;
        } else {
            auto textWindowCharHeight = textWindowPixelHeight / m_lines->m_charAdvance.y;
            popupWindowHeight = textWindowPixelHeight;
            float popupTopRow;
            auto topRow = m_lines->m_topRow;
            auto bottomRow = topRow + m_lines->m_numberOfLinesDisplayed;
            if (row - topRow < bottomRow - row) {
                if (row > textWindowCharHeight)
                    popupTopRow = row - 2;
                else
                    popupTopRow = 0;
            } else {
                if (bottomRow - row > textWindowCharHeight)
                    popupTopRow = row - 2;
                else
                    popupTopRow = bottomRow - textWindowCharHeight;
            }
            auto popupTopLineIndex = m_lines->rowToLineIndex(popupTopRow);
            windowYPosition = m_lines->m_lineIndexToScreen[popupTopLineIndex].y;
        }

        popupRect.Min = ImVec2(m_buttonRect.Min.x, windowYPosition);
        popupRect.Max = popupRect.Min + ImVec2(popupWindowWidth, popupWindowHeight);
        setPopupRect(popupRect);
        ImGui::SetNextWindowPos(popupRect.Min);

        auto popup_name = "ScrollableTooltip";
        ImGui::SetCursorScreenPos(m_buttonRect.Min);
        ImGui::InvisibleButton(m_hoverBoxID.c_str(), getBox().GetSize());
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenBlockedByPopup))
            ImGui::OpenPopup(popup_name);
        ImGuiWindowFlags popupFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar;
        if (ImGui::BeginPopup(popup_name, popupFlags)) {


            if (!m_lines->m_ignoreImGuiChild) {
                std::string textTitle = m_lines->m_title + m_codeID;
                ImGui::BeginChild(textTitle.c_str(), popupRect.GetSize(), false, ImGuiWindowFlags_None);
            }

            usePopupRect();
            ImGui::SetKeyboardFocusHere(-1);
            m_lines->printCodeFold(m_block);
            ImGui::EndChild();
            ImGui::EndPopup();
        }
    }

    void Lines::printCodeFold(const Range &block) {
        if (!Interval(0, size()).contains(block.getSelectedLines()))
            return;
        auto maxLineIndex = block.m_end.m_line;
        auto lineIndex = block.m_start.m_line;
        auto savedColors = m_unfoldedLines[lineIndex].m_colors;
        auto colors = getColors(m_unfoldedLines[lineIndex]);
        m_unfoldedLines[lineIndex].m_colors = colors;
        m_unfoldedLines[lineIndex].print(lineIndex, maxLineIndex);
        m_unfoldedLines[lineIndex].m_colors = savedColors;
        ImGui::NewLine();
        lineIndex = std::floor(lineIndex + 1.0F);
        while (lineIndex <= maxLineIndex) {
            savedColors = m_unfoldedLines[lineIndex].m_colors;
            colors = getColors(m_unfoldedLines[lineIndex]);
            m_unfoldedLines[lineIndex].m_colors = colors;
            m_unfoldedLines[lineIndex].print(lineIndex, maxLineIndex);
            m_unfoldedLines[lineIndex].m_colors = savedColors;
            ImGui::NewLine();
            lineIndex = std::floor(lineIndex + 1.0F);
        }
    }

    FoldedLine::FoldedLine(Lines *lines) : m_lines(lines) {
        m_row = -1;
        m_full = Range(Invalid,Invalid);
        m_cursorPosition = Invalid;
        m_selection = Range(Invalid, Invalid);
        m_ellipsisIndices.clear();
        m_blocks.clear();
        m_built = false;
        m_foldedLine = Line();
    }

    template<typename T> T operator+(const T &lhs, const T &rhs) {
        return (T)((i64) lhs + (i64)rhs);
    }

    void FoldedLine::insertCodeBlock(const Range& block) {
        if (m_lines == nullptr)
            return;
        if (!Interval(0, m_lines->size()).contains(block.getSelectedLines()))
            return;

        std::pair<std::string ,std::string> delimiters = {" "," "};
        if (m_lines->m_codeBlocks.m_delimiters.contains(block))
            delimiters = m_lines->m_codeBlocks.m_delimiters[block];
        Line lineStart = m_lines->m_unfoldedLines[block.m_start.m_line];
        Line lineEnd = m_lines->m_unfoldedLines[block.m_end.m_line];

        bool isSingleLineComment = delimiters.first == "//" || delimiters.first == "///";

        bool isIfDef = delimiters.first == "#ifdef" || delimiters.first == "#ifndef";

        bool appendClosingLine = true;
        Line delimiter;
        Range delimiterCoordinates = m_lines->m_codeBlocks.m_delimiterRanges[block];
        if (delimiterCoordinates.m_start == Invalid || delimiterCoordinates.m_end == Invalid)
            return;
        delimiterCoordinates.m_start = m_lines->lineCoordinates(delimiterCoordinates.m_start);
        delimiterCoordinates.m_end = m_lines->lineCoordinates(delimiterCoordinates.m_end);
        auto startColIndex = m_lines->lineCoordsIndex(delimiterCoordinates.m_start);
        auto endColIndex = m_lines->lineCoordsIndex(delimiterCoordinates.m_end);

        Flags startFlag(m_lines->m_unfoldedLines[delimiterCoordinates.m_start.m_line].m_flags[startColIndex]);
        Flags endFlag(m_lines->m_unfoldedLines[delimiterCoordinates.m_end.m_line].m_flags[endColIndex]);

        bool notActionable =  (m_lines->m_codeBlocks.m_actionable.contains(block) && !m_lines->m_codeBlocks.m_actionable[block]);

        if (notActionable) {
            startFlag.m_delimiterFlags.m_value = DelimiterValues::StartClosedNotActionable;
            endFlag.m_delimiterFlags.m_value = DelimiterValues::EndClosedNotActionable;
        } else {
            startFlag.m_delimiterFlags.m_value = DelimiterValues::StartClosed;
            endFlag.m_delimiterFlags.m_value = DelimiterValues::EndClosed;
        }

        if (m_row == -1) {
            m_blocks.push_back(block);
            m_full = block;
            char flagsForEllipsis = 0;

            if (delimiters.first == "import") {
                appendClosingLine = false;
                m_foldedLine = lineStart.subLine(0, 7);
            } else if (delimiters.first == "#include") {
                appendClosingLine = false;
                m_foldedLine = lineStart.subLine(0, 9);
                if (startFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                    startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::DirectiveDirective;
                if (endFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                    endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::DirectiveDirective;
            } else if (isSingleLineComment) {
                appendClosingLine = false;
                m_foldedLine = lineStart.subLine(m_lines->m_leadingLineSpaces[block.m_start.m_line], 1);
                if (delimiters.first == "//") {
                    if (startFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                        startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::LineComment;
                    if (endFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                        endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::LineComment;
                } else {
                    if (startFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                        startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::LineDocComment;
                    if (endFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                        endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::LineDocComment;
                }
                startFlag.m_delimiterFlags.m_value = DelimiterValues::StartClosedNotActionable;
                endFlag.m_delimiterFlags.m_value = DelimiterValues::EndClosedNotActionable;
            } else if (isIfDef) {
                appendClosingLine = false;
                flagsForEllipsis = std::to_underlying(TabCommentDirectiveValues::DirectiveDeactivated);
                if (startFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                    startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::DirectiveDirective;
                if (endFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                    endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::DirectiveDirective;
            } else if (notActionable) {
                if (delimiters.second == "*/") {
                    appendClosingLine = true;
                    m_foldedLine = lineStart.subLine(m_lines->m_leadingLineSpaces[block.m_start.m_line], 1);
                    if (delimiters.first == "/*") {
                        if (startFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                            startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::BlockComment;
                        if (endFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                            endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::BlockComment;
                    } else if (delimiters.first == "/**") {
                        if (startFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                            startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::BlockDocComment;
                        if (endFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                            endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::BlockDocComment;
                    } else if (delimiters.first == "/*!") {
                        if (startFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                            startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::GlobalDocComment;
                        if (endFlag.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                            endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::GlobalDocComment;
                    }
                } else {
                    appendClosingLine = false;
                    m_foldedLine = lineStart.trim(TrimMode::TrimEnd);
                    m_foldedLine.append(" ");
                }
            } else {
                if (delimiterCoordinates.m_start.m_line == block.m_start.m_line) {
                    m_foldedLine = lineStart.subLine(0, delimiterCoordinates.m_start.m_column + 1).trim(TrimMode::TrimEnd);
                } else {
                    m_foldedLine = lineStart.trim(TrimMode::TrimEnd);
                    delimiter = m_lines->m_unfoldedLines[delimiterCoordinates.m_start.m_line].subLine(delimiterCoordinates.m_start.m_column, delimiters.first.size());
                    m_foldedLine.append(" ");
                    m_foldedLine.append(delimiter);
                }
            }
            m_lines->m_unfoldedLines[delimiterCoordinates.m_start.m_line].m_flags[startColIndex] = startFlag.operator u8();
            m_lines->m_unfoldedLines[delimiterCoordinates.m_end.m_line].m_flags[endColIndex]     = endFlag.operator u8();

            i32 newIndex = m_foldedLine.size();
            auto const newPos = std::lower_bound(m_ellipsisIndices.begin(), m_ellipsisIndices.end(), newIndex);
            m_ellipsisIndices.insert(newPos, newIndex);

            if (!m_foldedLine.empty())
                flagsForEllipsis = std::to_underlying(Flags(m_foldedLine.m_flags.back()).m_tabCommentDirectiveFlags.m_value);
            std::string ellipsisFlags(3, flagsForEllipsis);
            LineIterator ellipsisBegin(Ellipsis.m_chars.begin(), Ellipsis.m_colors.begin(), ellipsisFlags.begin());
            LineIterator ellipsisEnd(Ellipsis.m_chars.end(), Ellipsis.m_colors.end(), ellipsisFlags.end());
            m_foldedLine.append(ellipsisBegin, ellipsisEnd);

            if (appendClosingLine) {
                if (delimiterCoordinates.m_end.m_line == block.m_end.m_line) {
                    if (delimiters.second == ";") {
                        auto line = lineEnd.subLine(delimiterCoordinates.m_end.m_column + 1, (u64) -1).trim(TrimMode::TrimBoth);
                        m_foldedLine.append(" ");
                        m_foldedLine.append(line);
                    } else {
                        auto line = lineEnd.subLine(delimiterCoordinates.m_end.m_column, (u64) -1).trim(TrimMode::TrimBoth);
                        m_foldedLine.append(line);
                    }
                } else {
                    auto line = lineEnd.trim(TrimMode::TrimBoth);
                    m_foldedLine.append(line);
                }
            }
        } else if (block.m_end.m_line == m_full.m_start.m_line) {
            Line line = lineStart.trim(TrimMode::TrimEnd);
            if (delimiterCoordinates.m_start.m_line > block.m_start.m_line) {
                delimiter = m_lines->m_unfoldedLines[delimiterCoordinates.m_start.m_line].subLine(delimiterCoordinates.m_start.m_column, delimiters.first.size());
                line.append(" ");
                line.append(delimiter);
            }
            if (!notActionable) {
                line.append(" ");
            }

            i32 newIndex = line.size();
            std::transform(m_ellipsisIndices.begin(), m_ellipsisIndices.end(), m_ellipsisIndices.begin(), [newIndex, this]
                (i32 index) {
                    return index + newIndex + 3 - m_lines->m_leadingLineSpaces[m_row];
                }
            );
            auto const newPos = std::lower_bound(m_ellipsisIndices.begin(), m_ellipsisIndices.end(), newIndex);
            m_ellipsisIndices.insert(newPos, newIndex);

            std::string ellipsisFlags(3, std::to_underlying(Flags(m_foldedLine.m_flags.back()).m_tabCommentDirectiveFlags.m_value));
            LineIterator ellipsisBegin(Ellipsis.m_chars.begin(), Ellipsis.m_colors.begin(), ellipsisFlags.begin());
            LineIterator ellipsisEnd(Ellipsis.m_chars.end(), Ellipsis.m_colors.end(), ellipsisFlags.end());
            line.append(ellipsisBegin, ellipsisEnd);

            if (!notActionable) {
                auto trimmedLine = m_foldedLine.trim(TrimMode::TrimBoth);
                line.append(trimmedLine);
            }
            m_foldedLine = line;
            m_blocks.insert(m_blocks.begin(), block);
            m_full.m_start = block.m_start;
        } else if (block.m_start.m_line == m_full.m_end.m_line) {
            if (block.m_start.m_line == delimiterCoordinates.m_start.m_line && lineStart.size() > (u32) (delimiterCoordinates.m_start.m_column + delimiters.first.size() + 1)) {
                u32 extra = lineStart.size() - (delimiterCoordinates.m_start.m_column + delimiters.first.size() + 1);
                m_foldedLine = m_foldedLine.subLine(0, m_foldedLine.size() - extra);
            }
            i32 newIndex = m_foldedLine.size();
            if (delimiterCoordinates.m_start.m_line > block.m_start.m_line) {
                delimiter = m_lines->m_unfoldedLines[delimiterCoordinates.m_start.m_line].subLine(delimiterCoordinates.m_start.m_column, delimiters.first.size());
                m_foldedLine.append(" ");
                newIndex += 1;
                m_foldedLine.append(delimiter);
                newIndex += delimiter.size();
            } else if ((delimiterCoordinates.m_start.m_line < block.m_start.m_line && notActionable) || delimiters.second == ";")  {
                m_foldedLine.append(" ");
                newIndex += 1;
            }

            auto const newPos = std::lower_bound(m_ellipsisIndices.begin(), m_ellipsisIndices.end(), newIndex);
            m_ellipsisIndices.insert(newPos, newIndex);

            std::string ellipsisFlags(3, std::to_underlying(Flags(m_foldedLine.m_flags.back()).m_tabCommentDirectiveFlags.m_value));
            LineIterator ellipsisBegin(Ellipsis.m_chars.begin(), Ellipsis.m_colors.begin(), ellipsisFlags.begin());
            LineIterator ellipsisEnd(Ellipsis.m_chars.end(), Ellipsis.m_colors.end(), ellipsisFlags.end());
            m_foldedLine.append(ellipsisBegin, ellipsisEnd);

            if (!notActionable) {
                auto line = lineEnd.subLine(delimiterCoordinates.m_end.m_column, (u64) -1).trim(TrimMode::TrimBoth);
                m_foldedLine.append(line);
            }
            m_blocks.push_back(block);
            m_full.m_end = block.m_end;
        }
        m_row = m_lines->lineIndexToRow(block.m_start.m_line);
        m_built = appendClosingLine;
    }

    void FoldedLine::loadSegments() {
        if (m_blocks.empty())
            return;
        m_foldedSegments.clear();
        m_unfoldedSegments.clear();
        i32 keyCount = (i32)m_blocks.size();
        m_foldedSegments.resize(2 * keyCount + 2);
        m_unfoldedSegments.resize(2 * keyCount + 2);
        if (m_lines == nullptr)
            return;
        bool blocksForDelimiters = false;
        if (keyCount == 2) {
            auto delimiter1 = m_lines->m_codeBlocks.m_delimiters[m_blocks[1]];
            blocksForDelimiters = delimiter1 == std::make_pair("if", "\n") ||
                                  delimiter1 == std::make_pair("while", "\n") ||
                                  delimiter1 == std::make_pair("for", "\n");
        }

        i32 foldedLineIndex = m_lines->rowToLineIndex(m_row);
        if (keyCount == 1 && m_lines->m_codeBlocks.m_actionable.contains(m_blocks[0]) && !m_lines->m_codeBlocks.m_actionable[m_blocks[0]]) {
            Range block = m_blocks[0];
            auto delimiters = m_lines->m_codeBlocks.m_delimiters[block];
            blocksForDelimiters = delimiters == std::make_pair("if", "\n") ||
                                  delimiters == std::make_pair("while", "\n") ||
                                  delimiters == std::make_pair("for", "\n");
            i32 point1;
            auto lineIndex = block.m_start.m_line;
            auto point2 = block.m_end;
            auto foldedPoint2 = m_lines->lineCoordinates( foldedLineIndex, m_ellipsisIndices[0] + Ellipsis.size());
            if (delimiters.first.starts_with(('/')))
                point1 = 1;
            else if (delimiters.second == "#endif")
                point1 = 0;
            else if (blocksForDelimiters) {
                point1 = block.m_start.m_column + 1;
                point2 = {block.m_end.m_line, 0};
                foldedPoint2 = m_lines->lineCoordinates( foldedLineIndex, m_ellipsisIndices[0]);
            } else
                point1 = delimiters.first.size() + 1;

            m_foldedSegments[0]   = m_lines->lineCoordinates( foldedLineIndex, 0);
            m_foldedSegments[1]   = m_lines->lineCoordinates( foldedLineIndex, point1);
            m_unfoldedSegments[0] = m_lines->lineCoordinates( lineIndex      , 0);
            m_unfoldedSegments[1] = m_lines->lineCoordinates( lineIndex      , point1);

            lineIndex = block.m_end.m_line;
            m_foldedSegments[2]   = foldedPoint2;
            m_foldedSegments[3]   = m_lines->lineCoordinates( foldedLineIndex, m_foldedLine.size());
            m_unfoldedSegments[2] = point2;
            m_unfoldedSegments[3] = m_lines->lineCoordinates( lineIndex      , m_lines->m_unfoldedLines[lineIndex].size());
            return;
        }

        Coordinates firstUnfoldedStart;
        Coordinates lastUnfoldedEnd;

        auto delimiterRanges = m_lines->m_codeBlocks.m_delimiterRanges;

        if (keyCount == 2 && m_lines->m_codeBlocks.m_delimiters[m_blocks[0]] == std::make_pair("(",")") && !m_lines->m_codeBlocks.m_actionable[m_blocks[1]]) {
            firstUnfoldedStart = {delimiterRanges[m_blocks[1]].m_start.m_line, 0};
            lastUnfoldedEnd = m_lines->lineCoordinates(delimiterRanges[m_blocks[1]].m_end.m_line, -1);

        } else {
            firstUnfoldedStart = m_lines->lineCoordinates(m_blocks[0].m_start.m_line, 0);
            lastUnfoldedEnd = m_lines->lineCoordinates(m_blocks.back().m_end.m_line, -1);
        }
        Segments delimiters(2 * keyCount + 2);
        for (i32 i = 0; i <= keyCount; i++) {
            delimiters[2 * i    ] = i == 0        ? firstUnfoldedStart : (blocksForDelimiters ? m_blocks[i - 1].m_end : m_lines->m_codeBlocks.m_delimiterRanges[m_blocks[i - 1]].m_end);
            delimiters[2 * i + 1] = i == keyCount ? lastUnfoldedEnd    : (blocksForDelimiters ? (i == 1 ? Coordinates(m_blocks[i].m_start.m_line + 1, 0) : m_blocks[i].m_start) : m_lines->m_codeBlocks.m_delimiterRanges[m_blocks[i]].m_start);

        }

        for (i32 i = 0; i <= keyCount; i++) {
            m_foldedSegments  [2 * i    ] = {foldedLineIndex, i > 0         ? (m_ellipsisIndices[i - 1] + 3) : 0};
            m_foldedSegments  [2 * i + 1] = {foldedLineIndex, i < keyCount  ? m_ellipsisIndices[i] - 1       : (i32) m_foldedLine.size()};
            m_unfoldedSegments[2 * i    ] = delimiters[2 * i];
            m_unfoldedSegments[2 * i + 1] = delimiters[2 * i + 1];

        }
    }

    void Lines::removeCodeBlocks() {
        for (auto &[row,foldedLine] : m_foldedLines) {
            for (auto i : std::ranges::views::reverse(foldedLine.m_blocksToRemove)) {
                openCodeFold(i);
            }
            foldedLine.m_blocksToRemove.clear();
            if (foldedLine.m_blocks.empty()) {
                m_foldedLines.erase(row);
            }
        }
    }

    void FoldedLine::removeCodeBlock(const Range& block) {
        if (m_lines == nullptr)
            return;
        Range delimiterCoordinates = m_lines->m_codeBlocks.m_delimiterRanges[block];
        if (delimiterCoordinates.m_start == Invalid || delimiterCoordinates.m_end == Invalid)
            return;
        auto startColIndex = m_lines->lineCoordsIndex(delimiterCoordinates.m_start);
        auto endColIndex = m_lines->lineCoordsIndex(delimiterCoordinates.m_end);

        Flags startFlag(m_lines->m_unfoldedLines[delimiterCoordinates.m_start.m_line].m_flags[startColIndex]);
        Flags endFlag(m_lines->m_unfoldedLines[delimiterCoordinates.m_end.m_line].m_flags[endColIndex]);
        startFlag.m_delimiterFlags.setOpen(true);
        endFlag.m_delimiterFlags.setOpen(true);
        m_lines->m_unfoldedLines[delimiterCoordinates.m_start.m_line].m_flags[startColIndex] = startFlag.operator u8();
        m_lines->m_unfoldedLines[delimiterCoordinates.m_end.m_line].m_flags[endColIndex] = endFlag.operator u8();

        if (m_lines->rowToLineIndex(m_row) == block.m_start.m_line) {
            m_foldedLine = m_foldedLine.subLine(m_ellipsisIndices[0], m_foldedLine.size() - m_ellipsisIndices[0]);
            m_row = m_lines->lineIndexToRow(block.m_end.m_line);
            m_blocks.erase(m_blocks.begin());
            m_ellipsisIndices.erase(m_ellipsisIndices.begin());
        } else {
            i32 index = 0;
            for (i32 i = 1; i < (i32)m_blocks.size(); i++) {
                if (m_blocks[i] == block) {
                    index = i;
                    break;
                }
            }
            m_foldedLine = m_foldedLine.subLine(0, m_ellipsisIndices[index]);

            for (i32 i = index + 1; i < (i32)m_blocks.size() ; i++) {
                m_blocksToRemove.push_back(m_blocks[i]);
            }
            m_ellipsisIndices.erase(m_ellipsisIndices.begin() + index);
            m_blocks.erase(m_blocks.begin() + index);
        }

        if (!m_blocks.empty()) {
            m_full.m_start = m_blocks.front().m_start;
            m_full.m_end = m_blocks.back().m_end;
            m_built = true;
        } else {
            m_full = Range(Invalid, Invalid);
            m_row = -1;
            m_cursorPosition = Invalid;
            m_foldedLine = Line();
            m_ellipsisIndices.clear();
            m_built = false;
        }
    }

    void TextEditor::renderText(const ImVec2 &textEditorSize) {
        m_lines.m_withinRender = true;
        preRender();
        auto drawList = ImGui::GetWindowDrawList();
        m_lines.m_cursorScreenPosition = ImGui::GetCursorScreenPos();

        m_topLineNumber = getTopLineNumber();
        float lineIndex = m_topLineNumber;

        float scrollY = 0.0F;
        if (m_lines.m_setScroll) {
            m_lines.setScroll(m_lines.m_scroll);
            scrollY = m_lines.m_scroll.y;
        } else {

            if (m_lines.m_setScrollX)
                m_lines.setScrollX();
            else
                m_lines.m_scroll.x = ImGui::GetScrollX();

            if (m_lines.m_setScrollY)
                m_lines.setScrollY();
            else
                m_lines.m_scroll.y = ImGui::GetScrollY();

            scrollY = m_lines.m_scroll.y;
        }

        if (m_lines.m_setTopRow)
            m_lines.setFirstRow();
        else
            m_lines.m_topRow = std::max<float>(0.0F, (scrollY - m_lines.m_topMargin) / m_lines.m_charAdvance.y);

        float row = m_lines.m_topRow;

        if (m_lines.m_textChanged) {
            m_lines.m_errorMarkers.clear();
        }
        m_lines.m_errorHoverBoxes.clear();

        m_longestDrawnLineLength = m_longestLineLength;
        if (!m_lines.isEmpty()) {
            if (!m_lines.m_codeFoldsDisabled) {
                if (m_lines.m_codeBlocks.m_blocks.empty())
                    m_lines.setAllCodeFolds(m_path);
                else
                    m_lines.initializeCodeFolds(m_path);

                if (m_lines.updateCodeFolds())
                    m_lines.setFocusAtCoords(m_lines.m_state.m_cursorPosition, false);
                m_lines.setRowToLineIndexMap();
                m_lines.getRowSegments();
            }

            bool focused = ImGui::IsWindowFocused();
            for (u32 i=0; i <= std::floor(m_lines.m_numberOfLinesDisplayed); i++) {
                if (!focused && m_lines.m_updateFocus) {
                    m_lines.m_state.m_cursorPosition = m_lines.m_focusAtCoords;
                    m_lines.resetCursorBlinkTime();
                    if (m_lines.m_scrollToCursor)
                        m_lines.ensureCursorVisible();

                    if (!this->m_lines.m_readOnly)
                        ImGui::SetKeyboardFocusHere(0);
                    m_lines.m_updateFocus = false;
                }

                lineIndex = rowToLineIndex((i32) row);
                if (lineIndex >= m_lines.size() || lineIndex < 0)
                    break;

                if (m_showLineNumbers) {
                    if (!m_lines.m_ignoreImGuiChild)
                        ImGui::EndChild();

                    drawBreakpoints(lineIndex, textEditorSize, drawList, "##lineNumbers");
                    drawLineNumbers(lineIndex);
                    if (!m_lines.m_codeFoldsDisabled)
                        drawCodeFolds(lineIndex, drawList);

                    drawBlockIndicators(drawList);
                    drawMatchedDelimiter();

                    if (!m_lines.m_ignoreImGuiChild) {
                        ImGui::EndChild();
                        ImGui::BeginChild(m_lines.m_title.c_str());
                    }
                }

                drawSelection(lineIndex, textEditorSize, drawList);
                drawButtons(lineIndex);

                if (m_showCursor)
                    drawCursor(lineIndex, textEditorSize, focused, drawList);

                u64 currentLineLength = drawColoredText(lineIndex, textEditorSize) + 1;
                if (currentLineLength > m_longestDrawnLineLength)
                    m_longestDrawnLineLength = currentLineLength;

                row = row + 1.0F;
            }

            m_lines.m_findReplaceHandler.getExcludedMatches().draw(&m_lines, textEditorSize);
        } else {
            m_lines.m_rowToLineIndex[0] = 1;
            m_topLineNumber = 1;
            lineIndex = 0;
            if (m_lines.m_unfoldedLines.empty())
                m_lines.m_unfoldedLines.emplace_back();
            m_lines.m_state.m_cursorPosition = lineCoordinates( 0, 0);
            if (m_showLineNumbers) {
                if (!m_lines.m_ignoreImGuiChild)
                    ImGui::EndChild();
                drawLineNumbers(0);
                if (!m_lines.m_ignoreImGuiChild)
                    ImGui::BeginChild(m_lines.m_title.c_str());
            }
            if (m_showCursor)
                drawCursor(0,textEditorSize, ImGui::IsWindowFocused(), drawList);
            ImGui::Dummy(m_lines.m_charAdvance);
        }

        postRender(row, "##lineNumbers");
        if (m_lines.m_scrollToCursor)
            m_lines.ensureCursorVisible();
        m_lines.m_withinRender = false;
    }

    std::string Lines::getColors(const Line &line) {
        auto colors = line.m_colors;
        for (LineIterator it = line.begin(); it != line.end(); ++it) {
            char color = *it.m_colorsIter;
            Flags flags(*it.m_flagsIter);
            if (!m_colorizerEnabled && (color <= std::to_underlying(PaletteIndex::PreprocessorDeactivated) || color == std::to_underlying(PaletteIndex::PreprocIdentifier)))
                color = std::to_underlying(PaletteIndex::Default);
            else if (flags.m_tabCommentDirectiveFlags.m_value != TabCommentDirectiveValues::NotATabCommentDirectiveFlag)
                color = std::to_underlying(getColorIndexFromFlags(flags));
            if (!m_semanticHighlighting && color >= std::to_underlying(PaletteIndex::Attribute) && color <= std::to_underlying(PaletteIndex::UnkIdentifier))
                color = std::to_underlying(PaletteIndex::Identifier);
            colors.replace(it - line.begin(), 1, 1, color);
        }

        return colors;
    }

    std::string Lines::getColors(i32  lineIndex) {
        const auto &line = (*this)[lineIndex];
        return getColors(line);
    }

    i64 TextEditor::drawColoredText(i32 lineIndex, const ImVec2 &textEditorSize) {
        auto line = m_lines[lineIndex];

        if (line.empty()) {
            ImGui::Dummy(m_lines.m_charAdvance);

            auto lineStart = m_lines.lineCoordinates(lineIndex, 0);
            drawText(lineStart, 0, 0);
            return 0;
        }

        auto colors = m_lines.getColors(lineIndex);

        auto lineSize = line.lineTextSize();

        i64 visibleSize = std::min((u64) textEditorSize.x, (u64) lineSize);
        i64 start = ImGui::GetScrollX();
        Coordinates head = Coordinates(lineIndex, start / m_lines.m_charAdvance.x);
        i64 textSize = m_lines.textDistanceToLineStart(head);
        auto maxColumn = line.maxColumn();
        if (textSize < start) {
            while (textSize < start && head.m_column < maxColumn) {
                head.m_column += 1;
                textSize = m_lines.textDistanceToLineStart(head);
            }
        } else {
            while (textSize > start && head.m_column > 0) {
                head.m_column -= 1;
                textSize = m_lines.textDistanceToLineStart(head);
            }
        }
        Coordinates current = Coordinates(lineIndex, (start + visibleSize) / m_lines.m_charAdvance.x);//line.substr(0, (start + visibleSize) / m_charAdvance.x);
        textSize = m_lines.textDistanceToLineStart(current);
        if (textSize < start + visibleSize) {
            while (textSize < start + visibleSize && current.m_column < maxColumn) {
                current.m_column += 1;
                textSize = m_lines.textDistanceToLineStart(current);
            }
        } else {
            while (textSize > start + visibleSize && current.m_column > 0) {
                current.m_column -= 1;
                textSize = m_lines.textDistanceToLineStart(current);
            }
        }

        u64 i = line.columnIndex(head.m_column);
        u64 maxI = line.columnIndex(current.m_column);
        while (i < maxI) {
            char color = std::clamp(colors[i], (char) PaletteIndex::Default, (char) ((u8) PaletteIndex::Max - 1));
            auto index = colors.find_first_not_of(color, i);
            if (index == std::string::npos)
                index = maxI;
            else
                index -= i;

            u32 tokenLength = std::clamp((u64) index, (u64) 1, maxI - i);
            i32 columnCoordinate = line.indexColumn(i);
            auto lineStart = m_lines.lineCoordinates(lineIndex, columnCoordinate);

            drawText(lineStart, tokenLength, color);

            i += tokenLength;
        }
        auto result = line.size();
        return result;
    }

    bool Lines::isMultiLineRow(i32 row) {
        return (m_foldedLines.contains(row) &&  !m_foldedLines.at(row).m_blocks.empty());
    }

    void TextEditor::preRender() {
        m_lines.m_charAdvance = calculateCharAdvance();
        m_lines.m_leftMargin = m_lines.m_charAdvance.x;
        for (i32 i = 0; i < (i32) PaletteIndex::Max; ++i) {
            auto color = ImGui::ColorConvertU32ToFloat4(s_paletteBase[i]);
            color.w *= ImGui::GetStyle().Alpha;
            s_palette[i] = ImGui::ColorConvertFloat4ToU32(color);
        }
        auto windowHeight = ImGui::GetWindowHeight() - m_lines.m_topMargin;
        if (m_scrollX)
            windowHeight -= ImGui::GetStyle().ScrollbarSize;
        m_lines.m_numberOfLinesDisplayed = windowHeight / m_lines.m_charAdvance.y;
        m_lines.m_maxY = ImGui::GetCurrentWindow()->Pos.y + ImGui::GetCurrentWindow()->Size.y - (m_lines.m_hasHorizScroll ? ImGui::GetStyle().ScrollbarSize : 0);
    }

    void TextEditor::drawSelection(float lineIndex, ImVec2 contentSize, ImDrawList *drawList) {
        pushClipRect(true, true);
        m_lines.drawSelectedText(m_lines.getSelection(), lineIndex, contentSize, [this, drawList](ImVec2 lineStartScreenPos, Interval selectionXInterval) {
            ImVec2 rectStart = ImVec2(lineStartScreenPos.x + selectionXInterval.m_start, lineStartScreenPos.y);
            ImVec2 rectEnd = ImVec2(lineStartScreenPos.x + selectionXInterval.m_end, lineStartScreenPos.y + m_lines.m_charAdvance.y);
            drawList->AddRectFilled(rectStart, rectEnd, s_palette[(i32) PaletteIndex::Selection]);
        });
        m_lines.getFindReplaceHandler()->drawCurrent(contentSize);

        ImGui::GetWindowDrawList()->PopClipRect();
    }

    ImVec2 Lines::getLineStartScreenPos(float leftMargin, float row) {
        return m_cursorScreenPosition + ImVec2(m_leftMargin + leftMargin, m_topMargin + std::floor(row) * m_charAdvance.y);
    }

    void TextEditor::drawBreakpoints(float lineIndex, const ImVec2 &contentSize, ImDrawList *editorDrawList, std::string title) {
        if (!m_lines.m_ignoreImGuiChild)
            ImGui::BeginChild(title.c_str());
        auto lineNumberDrawList = ImGui::GetWindowDrawList();
        auto row = m_lines.lineIndexToRow(lineIndex);
        auto lineStartScreenPos = m_lines.getLineStartScreenPos(0, row);
        ImVec2 lineNumberStartScreenPos = ImVec2(m_lines.m_lineNumbersStartPos.x + 2, lineStartScreenPos.y);
        auto start = lineStartScreenPos;
        auto windowWidth = m_lines.m_lineNumberFieldWidth + contentSize.x - (m_scrollY ? ImGuiStyle().ScrollbarSize : 0) - 3;
        ImVec2 end = lineStartScreenPos + ImVec2(windowWidth, m_lines.m_charAdvance.y);
        auto center = lineNumberStartScreenPos + ImVec2(m_lines.m_lineNumberFieldWidth - 2 * m_lines.m_charAdvance.x + 1_scaled, 0);
        auto barSize = ImGuiStyle().ScrollbarSize;

        if (m_lines.m_rowToFoldSegments.contains(row)) {
            bool circlesDrawn = false;
            for (auto segments : m_lines.m_rowToFoldSegments[row]) {
                if (segments.m_foldEnd.m_line != lineIndex && m_lines.m_breakpoints.contains(segments.m_foldEnd.m_line + 1))
                    start.x = segments.m_segment.m_start;
                if (m_lines.m_breakpoints.contains(segments.m_foldEnd.m_line + 1)) {
                    if (segments == m_lines.m_rowToFoldSegments[row].back())
                        end.x = lineNumberStartScreenPos.x + windowWidth;
                    else
                        end.x = segments.m_segment.m_end + m_lines.m_charAdvance.x;
                    pushClipRect(true);
                    editorDrawList->AddRectFilled(start, end, s_palette[(i32) PaletteIndex::Breakpoint]);
                    ImGui::PopClipRect();
                    if (!circlesDrawn) {
                        circlesDrawn = true;
                        lineNumberDrawList->PushClipRect(m_lines.m_lineNumbersStartPos, m_lines.m_lineNumbersStartPos + ImVec2(m_lines.m_lineNumberFieldWidth, contentSize.y - (m_scrollX ? barSize : 0)), true);
                        lineNumberDrawList->AddCircleFilled(center + ImVec2(0, m_lines.m_charAdvance.y) / 2, m_lines.m_charAdvance.y / 3, s_palette[(i32) PaletteIndex::Breakpoint]);
                        lineNumberDrawList->AddCircle(center + ImVec2(0, m_lines.m_charAdvance.y) / 2, m_lines.m_charAdvance.y / 3, s_palette[(i32) PaletteIndex::Default]);
                        lineNumberDrawList->PopClipRect();
                    }
                }
                Coordinates segmentStart = segments.m_foldEnd;
                if (m_lines.m_codeBlocks.m_starts.contains(segments.m_foldEnd)) {
                    auto keyValue = m_lines.m_codeBlocks.m_starts[segmentStart];
                    auto key = Range(segmentStart, keyValue);
                    if (m_lines.m_codeBlocks.m_state.contains(key) && !m_lines.m_codeBlocks.m_state[key]) {
                        for (i32 i = key.m_start.m_line + 1; i < key.m_end.m_line; i++) {
                            if (m_lines.m_breakpoints.contains(i + 1)) {
                                start.x = segments.m_segment.m_end + m_lines.m_charAdvance.x;
                                end.x = start.x + Ellipsis.lineTextSize();
                                pushClipRect(true);
                                editorDrawList->AddRectFilled(start, end, s_palette[(i32) PaletteIndex::Breakpoint]);
                                ImGui::PopClipRect();
                                if (!circlesDrawn) {
                                    circlesDrawn = true;
                                    lineNumberDrawList->PushClipRect(m_lines.m_lineNumbersStartPos, m_lines.m_lineNumbersStartPos + ImVec2(m_lines.m_lineNumberFieldWidth, contentSize.y - (m_scrollX ? barSize : 0)), true);
                                    lineNumberDrawList->AddCircleFilled(center + ImVec2(0, m_lines.m_charAdvance.y) / 2, m_lines.m_charAdvance.y / 3, s_palette[(i32) PaletteIndex::Breakpoint]);
                                    lineNumberDrawList->AddCircle(center + ImVec2(0, m_lines.m_charAdvance.y) / 2, m_lines.m_charAdvance.y / 3, s_palette[(i32) PaletteIndex::Default]);
                                    lineNumberDrawList->PopClipRect();
                                }
                            }
                        }
                    }
                }
            }
        } else if (m_lines.m_breakpoints.contains(lineIndex + 1)) {
            end = ImVec2(lineNumberStartScreenPos.x + windowWidth, lineStartScreenPos.y + m_lines.m_charAdvance.y);
            pushClipRect(true);
            editorDrawList->AddRectFilled(start, end, s_palette[(i32) PaletteIndex::Breakpoint]);
            ImGui::PopClipRect();

            lineNumberDrawList->PushClipRect(m_lines.m_lineNumbersStartPos, m_lines.m_lineNumbersStartPos + ImVec2(m_lines.m_lineNumberFieldWidth, contentSize.y - (m_scrollX ? barSize : 0)), true);
            lineNumberDrawList->AddCircleFilled(center + ImVec2(0, m_lines.m_charAdvance.y) / 2, m_lines.m_charAdvance.y / 3, s_palette[(i32) PaletteIndex::Breakpoint]);
            lineNumberDrawList->AddCircle(center + ImVec2(0, m_lines.m_charAdvance.y) / 2, m_lines.m_charAdvance.y / 3, s_palette[(i32) PaletteIndex::Default]);
            lineNumberDrawList->PopClipRect();
        }

        ImGui::SetCursorScreenPos(lineNumberStartScreenPos);
        ImGui::PushID((i32) (lineIndex + lineNumberStartScreenPos.y));
        auto boxSize = m_lines.m_charAdvance.x + (((u32) m_lines.m_charAdvance.x % 2) ? 4.0f : 3.0f);
        float buttonWidth = m_lines.m_lineNumberFieldWidth - (boxSize - 1) / 2 - 1;

        if (buttonWidth > 0 && m_lines.m_charAdvance.y > 0) {
            if (ImGui::InvisibleButton("##breakpoints", ImVec2(buttonWidth, m_lines.m_charAdvance.y))) {
                m_lines.toggleBreakpoint(lineIndex + 1);
                m_lines.setFocusAtCoords(m_lines.m_state.m_cursorPosition, false);
            }
        }

        if (ImGui::IsItemHovered() && (ImGui::IsKeyDown(ImGuiKey_RightShift) || ImGui::IsKeyDown(ImGuiKey_LeftShift))) {
            if (ImGui::BeginTooltip()) {
                auto lineCursor = m_lines.m_state.m_cursorPosition.m_line + 1;
                auto columnCursor = std::min(m_lines.m_state.m_cursorPosition.m_column + 1, m_lines.lineMaxColumn(m_lines.m_state.m_cursorPosition.m_line) + 1);
                ImGui::Text("(%d/%d)", lineCursor, columnCursor);
            }
            ImGui::EndTooltip();
        }
        ImGui::PopID();

    }

    void TextEditor::pushClipRect(bool clipWidth, bool clipDrawList) {
        auto window = ImGui::GetCurrentWindow();
        auto barSize = ImGui::GetStyle().ScrollbarSize;
        auto rectMin = window->Pos;
        auto clipScrollBars = ImVec2(0, m_scrollX ? barSize : 0);
        if (clipWidth)
            clipScrollBars.x = m_scrollY ? barSize : 0;
        auto rectMax = rectMin + window->Size - clipScrollBars;
        if (clipDrawList)
            ImGui::GetWindowDrawList()->PushClipRect(rectMin, rectMax, true);
        else
            ImGui::PushClipRect(rectMin, rectMax, true);
    }

    void TextEditor::drawLineNumbers(float lineIndex) {
        pushClipRect(false);
        auto row = m_lines.lineIndexToRow(lineIndex);
        auto lineStartScreenPos = m_lines.getLineStartScreenPos(0, row);
        ImVec2 lineNumberStartScreenPos = ImVec2(m_lines.m_lineNumbersStartPos.x + 3, lineStartScreenPos.y);
        auto lineNumber = lineIndex + 1;
        if (lineNumber <= 0)
            return;
        auto color = s_palette[(i32) PaletteIndex::LineNumber];
        auto cursorRow = m_lines.lineIndexToRow(m_lines.m_state.m_cursorPosition.m_line);
        i32 lineNumberToDraw = (i32) lineNumber;
        if (cursorRow == row && m_showCursor) {
            color = s_palette[(i32) PaletteIndex::Default];
            if (m_lines.isMultiLineRow(row)) {
                lineNumberToDraw = m_lines.m_state.m_cursorPosition.m_line + 1;
            }
        }

        i32 padding = std::floor(std::log10(m_lines.size())) - std::floor(std::log10((float)lineNumberToDraw));
        std::string lineNumberStr = std::string(padding, ' ') + std::to_string(lineNumberToDraw);

        TextUnformattedColoredAt(lineNumberStartScreenPos, color, lineNumberStr.c_str());
        ImGui::PopClipRect();
    }

    void TextEditor::drawCursor(float lineIndex, const ImVec2 &contentSize, bool focused, ImDrawList *drawList) {
        pushClipRect(true);
        auto row = m_lines.lineIndexToRow(lineIndex);
        auto foldedCursorPosition = m_lines.unfoldedToFoldedCoords(m_lines.m_state.m_cursorPosition);
        auto lineStartScreenPos = m_lines.getLineStartScreenPos(0, row);
        ImVec2 lineNumberStartScreenPos = ImVec2(m_lines.m_lineNumbersStartPos.x, lineStartScreenPos.y);
        Coordinates lineCoords = lineCoordinates(lineIndex+1, 0);

        if (lineStartScreenPos == ImVec2(-1, -1)) {
            for (auto key: m_lines.m_codeBlocks.m_blocks) {
                if (key.contains(lineCoords) && m_lines.m_codeBlocks.m_state.contains(key) && !m_lines.m_codeBlocks.m_state[key]) {
                    row = m_lines.m_multiLinesToRow[lineIndex + 1];
                    i32 multilineLineIndex = rowToLineIndex(row);
                    if (m_lines.m_rowToFoldSegments.contains(row) && m_lines.m_rowToFoldSegments[row].size() > 1) {
                        FoldSegment result = *std::find_if(m_lines.m_rowToFoldSegments[row].begin(), m_lines.m_rowToFoldSegments[row].end(), [&](const FoldSegment &segment) {
                            return segment.m_foldEnd == key.m_end;
                        });
                        lineStartScreenPos = ImVec2(result.m_segment.m_start + m_lines.m_unfoldedLines[0].stringTextSize(std::string(m_lines.m_leadingLineSpaces[key.m_end.m_line], ' ')), m_lines.m_lineIndexToScreen[multilineLineIndex].y);
                    }
                    break;
                }
            }
        }

        auto timeEnd = ImGui::GetTime() * 1000;
        auto elapsed = timeEnd - m_lines.m_startTime;
        auto foldedLineIndex = rowToLineIndex(lineIndexToRow(foldedCursorPosition.m_line));
        if (foldedLineIndex == (i32) lineIndex) {
            if (focused && elapsed > s_cursorBlinkOnTime) {
                float width = 1.0f;
                u64 charIndex = m_lines.lineCoordsIndex(foldedCursorPosition);
                float cx = m_lines.textDistanceToLineStart(foldedCursorPosition);
                if (m_overwrite && charIndex < m_lines.m_unfoldedLines[foldedCursorPosition.m_line].size()) {
                    auto charSize = utf8CharLength(m_lines.m_unfoldedLines[foldedCursorPosition.m_line][charIndex]);
                    std::string s = m_lines.m_unfoldedLines[foldedCursorPosition.m_line].substr(charIndex, charSize);
                    width = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, s.c_str()).x;
                }
                ImVec2 rectStart(lineStartScreenPos.x + cx, lineStartScreenPos.y);
                ImVec2 rectEnd(lineStartScreenPos.x + cx + width, lineStartScreenPos.y + m_lines.m_charAdvance.y);
                drawList->AddRectFilled(rectStart, rectEnd, s_palette[(i32) PaletteIndex::Cursor]);
                if (elapsed > s_cursorBlinkInterval)
                    m_lines.m_startTime = timeEnd;
            }
            if (!m_lines.hasSelection()) {
                auto end = ImVec2(lineNumberStartScreenPos.x + contentSize.x + m_lines.m_lineNumberFieldWidth, lineStartScreenPos.y + m_lines.m_charAdvance.y);
                drawList->AddRectFilled(lineStartScreenPos, end, s_palette[(i32) (focused ? PaletteIndex::CurrentLineFill : PaletteIndex::CurrentLineFillInactive)]);
                drawList->AddRect(lineStartScreenPos, end, s_palette[(i32) PaletteIndex::CurrentLineEdge], 1.0f);
            }
        }
        ImGui::PopClipRect();
    }

    void TextEditor::drawButtons(float lineIndex) {
        auto row = m_lines.lineIndexToRow(lineIndex);
         auto lineStartScreenPos = m_lines.getLineStartScreenPos(0, row);
        auto lineText = m_lines.m_unfoldedLines[lineIndex].m_chars;
        Coordinates gotoKey = lineCoordinates( lineIndex + 1, 1);
        if (gotoKey != Invalid) {
            std::string errorLineColumn;
            bool found = false;
            for (auto text: m_lines.m_clickableText) {
                text += getSourceCodeEditor()->getPath() + ":";
                if (lineText.starts_with(text)) {
                    errorLineColumn = lineText.substr(text.size());
                    if (!errorLineColumn.empty()) {
                        found = true;
                        break;
                    }
                }
            }
            if (found) {
                i32 currLine = 0, currColumn = 0;
                if (auto idx = errorLineColumn.find(':'); idx != std::string::npos) {
                    auto errorLine = errorLineColumn.substr(0, idx);
                    if (!errorLine.empty())
                        currLine = std::stoi(errorLine) - 1;
                    auto errorColumn = errorLineColumn.substr(idx + 1);
                    if (!errorColumn.empty())
                        currColumn = std::stoi(errorColumn) - 1;
                }
                TextEditor::Coordinates errorPos = getSourceCodeEditor()->m_lines.lineCoordinates(currLine, currColumn);
                if (errorPos != Invalid) {
                    ImVec2 errorStart = ImVec2(lineStartScreenPos.x, lineStartScreenPos.y);
                    auto lineEnd = m_lines.lineCoordinates(lineIndex, -1);
                    if (lineEnd != Invalid) {
                        ImVec2 errorEnd = ImVec2(lineStartScreenPos.x + m_lines.textDistanceToLineStart(lineEnd), lineStartScreenPos.y + m_lines.m_charAdvance.y);
                        ErrorGotoBox box = ErrorGotoBox(ImRect(errorStart, errorEnd), m_lines.m_maxY, errorPos, getSourceCodeEditor());
                        m_lines.m_errorGotoBoxes[gotoKey] = box;
                        CursorChangeBox cursorBox = CursorChangeBox(ImRect(errorStart, errorEnd), m_lines.m_maxY);
                        m_lines.m_cursorBoxes[gotoKey] = cursorBox;
                    }
                }
            }
            if (m_lines.m_cursorBoxes.find(gotoKey) != m_lines.m_cursorBoxes.end()) {
                auto box = m_lines.m_cursorBoxes[gotoKey];
                if (box.trigger())
                    box.callback();
            }

            if (m_lines.m_errorGotoBoxes.find(gotoKey) != m_lines.m_errorGotoBoxes.end()) {
                auto box = m_lines.m_errorGotoBoxes[gotoKey];
                if (box.trigger())
                    box.callback();
            }
        }
        row = m_lines.lineIndexToRow(lineIndex);
        if (m_lines.m_rowCodeFoldTooltips.contains(row)) {
            for (auto codeFoldTooltip: m_lines.m_rowCodeFoldTooltips[row]) {
                if (codeFoldTooltip.trigger())
                    codeFoldTooltip.callback();
                else
                    codeFoldTooltip.resetButtonRect();
            }
        }
    }

    void TextEditor::drawText(Coordinates &lineStart, u32 tokenLength, unsigned char color) {
        pushClipRect(true);
        auto row = m_lines.lineIndexToRow(lineStart.m_line);
        auto begin = m_lines.getLineStartScreenPos(0, row);
        i32 renderColor = color;
        Line line = m_lines[lineStart.m_line];
        auto i = line.columnIndex(lineStart.m_column);
        auto text = line.substr(i, tokenLength);

        begin.x += line.textSize(i);
#ifndef IMHEX_TESTS
        if (color <= (char) PaletteIndex::Comment && color >= (char) PaletteIndex::DocComment)
            fonts::CodeEditor().pushItalic();
#endif
        auto index = text.find_first_not_of(' ');
        if (index == 0)
            TextUnformattedColoredAt(begin, s_palette[renderColor], text.c_str());
        else {
            auto totalSpacesSize = tokenLength;
            if (index != std::string::npos)
                totalSpacesSize = index;
            if (m_showWhitespaces) {
                if (usingSpacesForTabs())
                    begin.x = PrintWhiteSpacesAt(begin, totalSpacesSize);
                else {
                    std::string flags = line.substr(i, totalSpacesSize, Line::LinePart::TabCommentDirectiveFlags);
                    auto tabStart = flags.find(std::to_underlying(Line::TabCommentDirectiveValues::TabStart));
                    i32 tabSize = 0;
                    i32 tabEnd = 0;
                    while (tabStart != std::string::npos) {
                        auto spaceSize = tabStart - tabEnd;
                        begin.x = PrintWhiteSpacesAt(begin, spaceSize);
                        totalSpacesSize -= spaceSize;
                        auto nextFlaggedTabStart = flags.find_first_not_of(std::to_underlying(Line::TabCommentDirectiveValues::TabFiller), tabStart + 1);
                        if (nextFlaggedTabStart == std::string::npos)
                            nextFlaggedTabStart = flags.size();
                        i32 flaggedTabSize = nextFlaggedTabStart - tabStart;
                        tabSize = m_tabSize - (tabStart % m_tabSize);
                        if (tabSize != flaggedTabSize)
                            line.erase(tabStart + tabSize, flaggedTabSize - tabSize);

                        begin.x = PrintTabAt(begin, tabSize);
                        tabEnd = tabStart + tabSize;
                        totalSpacesSize -= tabSize;
                        tabStart = flags.find(std::to_underlying(Line::TabCommentDirectiveValues::TabStart), tabStart + 1);
                    }
                    if (totalSpacesSize > 0)
                        begin.x = PrintWhiteSpacesAt(begin, totalSpacesSize);
                }
            } else {
                begin.x += line.textSize(totalSpacesSize);
            }
            if (tokenLength > totalSpacesSize) {
                text = text.substr(totalSpacesSize);
                TextUnformattedColoredAt(begin, s_palette[renderColor], text.c_str());
            }
        }
#ifndef IMHEX_TESTS
        if (color <= (char) PaletteIndex::Comment && color >= (char) PaletteIndex::DocComment)
           fonts::CodeEditor().pop();
#endif
        ErrorMarkers::iterator errorIt;
        auto errorHoverBoxKey = lineStart;
        if (errorIt = std::find_if(m_lines.m_errorMarkers.begin(), m_lines.m_errorMarkers.end(), [&](const auto &item) {
                return item.first >= errorHoverBoxKey && item.first < errorHoverBoxKey + Coordinates(0, tokenLength);
            }); errorIt != m_lines.m_errorMarkers.end()) {
            auto errorMessage = errorIt->second.second;
            auto errorLength = errorIt->second.first;
            if (errorLength == 0 && line.size() > (u32) i + 1)
                errorLength = line.size() - i - 1;
            if (errorLength > 0) {
                auto end = underWavesAt(begin, errorLength, s_palette[(i32) PaletteIndex::ErrorMarker]);
                ErrorHoverBox box = ErrorHoverBox(ImRect(begin, end), m_lines.m_maxY, errorHoverBoxKey, errorMessage.c_str());
                m_lines.m_errorHoverBoxes[errorHoverBoxKey] = box;
            }
        }

        if (m_lines.m_errorHoverBoxes.find(errorHoverBoxKey) != m_lines.m_errorHoverBoxes.end()) {
            auto errorHoverBox = m_lines.m_errorHoverBoxes[errorHoverBoxKey];
            if (errorHoverBox.trigger())
                errorHoverBox.callback();
        }

        lineStart = lineStart + lineCoordinates( 0, tokenLength);
        ImGui::PopClipRect();
    }

    CodeFold::CodeFold(Lines *lines, TextEditor::Range block, const ImRect &startBox, const ImRect &endBox, float maxY) :
            ActionableBox(startBox, maxY), m_lines(lines), m_block(block), m_codeFoldStartCursorBox(startBox, maxY), m_codeFoldEndActionBox(endBox, maxY), m_codeFoldEndCursorBox(endBox, maxY) {

        if (m_lines == nullptr)
            return;
        if (lines->m_codeFolds.empty())
            return;
        if (!lines->m_codeFolds.contains(block))
            lines->m_codeFolds[block] = *this;
        if (!lines->m_codeBlocks.m_blocks.contains(block))
            lines->m_codeBlocks.m_blocks.insert(block);
        lines->m_codeBlocks.m_starts[block.m_start] = block.m_end;
        lines->m_codeBlocks.m_ends[block.m_end] = block.m_start;
        if (!lines->m_codeBlocks.m_state.contains(block))
            lines->m_codeBlocks.m_state[block] = true;
    }

    void TextEditor::postRender(float row, std::string title) {
        row--;
        auto lineStartScreenPos = m_lines.getLineStartScreenPos(0, row);

        float globalRowMax = m_lines.getGlobalRowMax();
        auto rowMax = m_lines.getMaxDisplayedRow();
        float xPadding = m_longestDrawnLineLength * m_lines.m_charAdvance.x + (m_scrollY ? ImGui::GetStyle().ScrollbarSize : 0);
        float yPadding = (globalRowMax - rowMax) * m_lines.m_charAdvance.y + ImGui::GetWindowHeight();
        if (!m_lines.m_ignoreImGuiChild) {
            ImGui::EndChild();
            if (m_showLineNumbers) {
                ImGui::BeginChild(title.c_str());
                ImGui::SetCursorScreenPos(ImVec2(m_lines.m_lineNumbersStartPos.x, lineStartScreenPos.y));
                ImGui::Dummy(ImVec2(m_lines.m_lineNumberFieldWidth, yPadding));
                ImGui::EndChild();
            }
            ImGui::BeginChild(m_lines.m_title.c_str());
        }

        ImGui::SetCursorScreenPos(lineStartScreenPos);
        ImGui::Dummy(ImVec2(xPadding, yPadding));

        if (m_topMarginChanged) {
            m_topMarginChanged = false;
            auto window = ImGui::GetCurrentWindow();
            auto maxScroll = window->ScrollMax.y;
            if (maxScroll > 0) {
                auto oldScrollY = ImGui::GetScrollY();
                m_shiftedScrollY = oldScrollY + m_newTopMargin - m_lines.m_topMargin;

                ImGui::SetScrollY(m_shiftedScrollY);
                m_lines.m_topMargin = m_newTopMargin;

                m_lines.ensureCursorVisible();
            }
        }
    }

    ImVec2 TextEditor::calculateCharAdvance() const {
        const float fontSize = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, -1.0f, "#", nullptr, nullptr).x;
        return {fontSize, GImGui->FontSize * m_lineSpacing};
    }

    float Lines::textDistanceToLineStart(const Coordinates &aFrom) {
        if (m_lineIndexToScreen[aFrom.m_line] == ImVec2(-1,-1))
            return 0.0f;
        auto line = (*this)[aFrom.m_line];
        i32 colIndex = lineCoordsIndex(aFrom);
        auto substr1 = line.m_chars.substr(0, colIndex);
        auto substr2 = line.m_chars.substr(colIndex, line.m_chars.size() - colIndex);
        if (substr2.size() < substr1.size()) {
            auto distanceToEnd = line.stringTextSize(substr2);
            line.m_lineMaxColumn = line.lineTextSize();
            return line.m_lineMaxColumn - distanceToEnd;
        }
        return line.stringTextSize(substr1);
    }

    void TextEditor::drawCodeFolds(float lineIndex, ImDrawList *drawList) {
        auto codeFoldKeyLine = lineIndex;
        auto row = m_lines.lineIndexToRow(codeFoldKeyLine);
        auto state = m_lines.m_rowToFoldSymbol[row];

        if (m_lines.m_codeFoldHighlighted != InvalidRange) {
            Range key1, key2;
            if (m_lines.m_foldedLines.contains(row)) {
                auto &foldedLine = m_lines.m_foldedLines.at(row);
                if (m_lines.m_codeBlocks.m_ends.contains(foldedLine.m_full.m_start))
                    key1 = Range(m_lines.m_codeBlocks.m_ends[foldedLine.m_full.m_start], foldedLine.m_full.m_start);
                else
                    key1 = Range(foldedLine.m_full.m_start, m_lines.m_codeBlocks.m_starts[foldedLine.m_full.m_start]);
                if (m_lines.m_codeBlocks.m_starts.contains(foldedLine.m_full.m_end))
                    key2 = Range(foldedLine.m_full.m_end, m_lines.m_codeBlocks.m_starts[foldedLine.m_full.m_end]);
                else
                    key2 = Range(m_lines.m_codeBlocks.m_ends[foldedLine.m_full.m_end], foldedLine.m_full.m_end);

                if (m_lines.m_codeFoldHighlighted == key1) {
                    if (m_lines.m_codeBlocks.m_state.contains(m_lines.m_codeFoldHighlighted) && !m_lines.m_codeBlocks.m_state[m_lines.m_codeFoldHighlighted])
                        state = FoldSymbol::Square;
                    else {
                        if (lineIndexToRow(codeFoldKeyLine) == lineIndexToRow(key1.m_start.m_line))
                            state = FoldSymbol::Down;
                        else if (lineIndexToRow(codeFoldKeyLine) == lineIndexToRow(key1.m_end.m_line))
                            state = FoldSymbol::Up;
                    }
                } else if (m_lines.m_codeFoldHighlighted == key2) {
                    if (m_lines.m_codeBlocks.m_state.contains(key2) && !m_lines.m_codeBlocks.m_state[key2])
                        state = FoldSymbol::Square;
                    else {
                        if (lineIndexToRow(codeFoldKeyLine) == lineIndexToRow(key2.m_start.m_line))
                            state = FoldSymbol::Down;
                        else if (lineIndexToRow(codeFoldKeyLine) == lineIndexToRow(key2.m_end.m_line))
                            state = FoldSymbol::Up;
                    }
                }
            } else if (m_lines.m_codeFoldHighlighted.m_start.m_line == codeFoldKeyLine) {
                if (m_lines.m_codeBlocks.m_state.contains(m_lines.m_codeFoldHighlighted) && !m_lines.m_codeBlocks.m_state[m_lines.m_codeFoldHighlighted])
                    state = FoldSymbol::Square;
                else
                    state = FoldSymbol::Down;
            } else if (m_lines.m_codeFoldHighlighted.m_end.m_line == codeFoldKeyLine) {
                if (m_lines.m_codeBlocks.m_state.contains(m_lines.m_codeFoldHighlighted) && !m_lines.m_codeBlocks.m_state[m_lines.m_codeFoldHighlighted])
                    state = FoldSymbol::Square;
                else
                    state = FoldSymbol::Up;
            }
        }

        i32 lineColor;
        Interval highlightedRowInterval = Interval(m_lines.lineIndexToRow(m_lines.m_codeFoldHighlighted.m_start.m_line), m_lines.lineIndexToRow(m_lines.m_codeFoldHighlighted.m_end.m_line));

        if (highlightedRowInterval.contains(row) && (state == FoldSymbol::Line ||
             row == highlightedRowInterval.m_start || row == highlightedRowInterval.m_end))
            lineColor = ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_ScrollbarGrabActive]);
        else
            lineColor = ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_Border]);

        renderCodeFolds(row, drawList, lineColor, state);

    }

    void TextEditor::drawBlockIndicators(ImDrawList *drawList) {
        pushClipRect(false);
        for (auto &range: m_lines.m_codeBlocks.m_blocks) {
            if (range == s_globalScope)
                continue;
            if (range.contains(m_lines.m_state.m_cursorPosition)) {
                auto blockStartScreenPos = m_lines.getLineStartScreenPos(0, lineIndexToRow(range.m_start.m_line));
                auto maxRow = std::min(m_lines.getMaxDisplayedRow(), lineIndexToRow(std::min(m_lines.size() - 1,range.m_end.m_line)));
                auto blockEndScreenPos = m_lines.getLineStartScreenPos(0, maxRow);

                if (blockStartScreenPos != ImVec2(-1, -1) && blockEndScreenPos != ImVec2(-1, -1)) {
                    float lineX = m_lines.m_lineNumbersStartPos.x + m_lines.m_lineNumberFieldWidth - m_lines.m_charAdvance.x + 1_scaled;
                    ImVec2 p1 = ImVec2(lineX, blockStartScreenPos.y);
                    ImVec2 p2 = ImVec2(lineX, blockEndScreenPos.y + m_lines.m_charAdvance.y - 1_scaled);
                    drawList->AddLine(p1, p2, ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_ButtonHovered]), 1.0f);
                }
                break;
            }
        }
        ImGui::PopClipRect();
    }

    void TextEditor::drawMatchedDelimiter() {
        if (m_lines.m_matchedDelimiter.cursorNearDelimiter(&m_lines))
            m_lines.m_matchedDelimiter.findMatchingDelimiter(&m_lines);
    }

    void TextEditor::renderCodeFolds(i32 row, ImDrawList *drawList, i32 color, FoldSymbol state) {
        auto boxSize = m_lines.m_charAdvance.x + (((u32)m_lines.m_charAdvance.x % 2) ? 4.0f : 3.0f);
        auto verticalMargin = m_lines.m_charAdvance.y - boxSize;
        auto horizontalMargin = m_lines.m_lineNumberFieldWidth - (boxSize - 1) / 2;
        auto lineStartScreenPos = m_lines.getLineStartScreenPos(horizontalMargin, row);
        auto numberLineStartScreenPos = ImVec2(m_lines.m_lineNumbersStartPos.x + m_lines.m_lineNumberFieldWidth, lineStartScreenPos.y);

        auto contentSize = ImVec2(m_lines.m_lineNumberFieldWidth + boxSize, m_lines.m_numberOfLinesDisplayed * m_lines.m_charAdvance.y);
        drawList->PushClipRect(m_lines.m_lineNumbersStartPos, m_lines.m_lineNumbersStartPos + contentSize, true);

        if (state == FoldSymbol::Square) {
            renderSquare(numberLineStartScreenPos, drawList, boxSize - 1, verticalMargin, color);
            renderPlus(numberLineStartScreenPos, drawList, boxSize, std::floor(verticalMargin / 2), color);
        } else if (state == FoldSymbol::Down) {
            renderPointingDown(numberLineStartScreenPos, drawList, boxSize - 1, verticalMargin, color);
            renderMinus(numberLineStartScreenPos, drawList, boxSize, std::floor(verticalMargin / 4), color);
        } else if (state == FoldSymbol::Up) {
            renderPointingUp(numberLineStartScreenPos, drawList, boxSize - 1, verticalMargin, color);
            renderMinus(numberLineStartScreenPos, drawList, boxSize, std::floor(3 * verticalMargin / 4), color);
        } else {
            auto startPos = numberLineStartScreenPos;
            drawList->AddLine(startPos, startPos + ImVec2(0, m_lines.m_charAdvance.y), color, 1.0f);
        }
        drawList->PopClipRect();
    }

    void TextEditor::renderVerticals(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        ImVec2 p = ImVec2(lineStartScreenPos.x - boxSize / 2, lineStartScreenPos.y + verticalMargin);
        ImVec2 py = ImVec2(0, boxSize);
        drawList->AddLine(p, p + py, color, 1.0f);
        ImVec2 px = ImVec2(boxSize, 0);
        drawList->AddLine(p + px, p + px + py, color, 1.0f);

        for (i32 i = 1; i < boxSize; i++) {
            ImVec2 pxi = ImVec2(i, 0);
            drawList->AddLine(p + pxi, p + pxi + py, s_palette[(i32)PaletteIndex::Background],1.0f);
        }
    }

    void TextEditor::renderMinus(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        ImVec2 p = ImVec2(lineStartScreenPos.x - (boxSize - 1) / 2 + 2, lineStartScreenPos.y + (boxSize - 1) / 2 + verticalMargin);
        ImVec2 px = ImVec2(boxSize - 5, 0);
        drawList->AddLine(p, p + px, color, 1.0f);
    }

    void TextEditor::renderPlus(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        renderMinus(lineStartScreenPos, drawList, boxSize, verticalMargin, color);
        ImVec2 p = ImVec2(lineStartScreenPos.x, lineStartScreenPos.y + 2 + verticalMargin);
        ImVec2 py = ImVec2(0, boxSize - 5);
        drawList->AddLine(p, p + py, color, 1.0f);
    }

    void TextEditor::renderTopHorizontal(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        ImVec2 p = ImVec2(lineStartScreenPos.x - boxSize / 2, lineStartScreenPos.y + verticalMargin);
        ImVec2 px = ImVec2(boxSize, 0);
        drawList->AddLine(p, p + px, color, 1.0f);
    }

    void TextEditor::renderBottomHorizontal(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        ImVec2 p = ImVec2(lineStartScreenPos.x - boxSize / 2, lineStartScreenPos.y + boxSize + verticalMargin);
        ImVec2 px = ImVec2(boxSize, 0);
        drawList->AddLine(p, p + px, color, 1.0f);
    }

    void TextEditor::renderSquare(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        renderVerticals(lineStartScreenPos, drawList, boxSize, 0, color);
        renderVerticals(lineStartScreenPos, drawList, boxSize, verticalMargin, color);
        renderTopHorizontal(lineStartScreenPos, drawList, boxSize, 0, color);
        renderBottomHorizontal(lineStartScreenPos, drawList, boxSize, verticalMargin, color);
    }

    void TextEditor::renderPointingUp(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        ImVec2 p1 = ImVec2(lineStartScreenPos.x - boxSize / 2, lineStartScreenPos.y + verticalMargin);
        ImVec2 px = ImVec2(boxSize, 0);
        ImVec2 py = ImVec2(0, boxSize);

        for (i32 i = 1; i < boxSize / 2; i++) {
            ImVec2 pxi = ImVec2(i, 0);
            ImVec2 pyi = ImVec2(0, boxSize / 2 - verticalMargin - i + 2);
            drawList->AddLine(p1 + py + pxi, p1 + pxi + pyi, s_palette[(i32) PaletteIndex::Background], 1.0f);
        }

        for (i32 i = boxSize / 2; i < boxSize;  i++) {
            ImVec2 pxi = ImVec2(i, 0);
            ImVec2 pyi = ImVec2(0, i - boxSize / 2 - verticalMargin + 2);
            drawList->AddLine(p1 + py + pxi, p1 + pxi + pyi, s_palette[(i32) PaletteIndex::Background], 1.0f);
        }

        renderVerticals(lineStartScreenPos, drawList, boxSize, verticalMargin, color);
        renderBottomHorizontal(lineStartScreenPos, drawList, boxSize, verticalMargin, color);

        ImVec2 p2 = lineStartScreenPos;
        drawList->AddLine(p1, p2, color, 1.0f);
        drawList->AddLine(p1 + px, p2, color, 1.0f);
    }

    void TextEditor::renderPointingDown(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color) {
        ImVec2 p1 = ImVec2(lineStartScreenPos.x - boxSize / 2, lineStartScreenPos.y);
        ImVec2 px = ImVec2(boxSize, 0);
        ImVec2 py = ImVec2(0, boxSize);

        for (i32 i = 1; i < boxSize / 2; i++) {
            ImVec2 pxi = ImVec2(i, 0);
            ImVec2 pyi = ImVec2(0, verticalMargin - boxSize / 2 + i - 2);
            drawList->AddLine(p1 + pxi, p1 + py + pxi + pyi, s_palette[(i32) PaletteIndex::Background], 1.0f);
        }
        for (i32 i = boxSize / 2; i < boxSize;  i++) {
            ImVec2 pxi = ImVec2(i, 0);
            ImVec2 pyi = ImVec2(0, verticalMargin + boxSize / 2 - i - 2);
            drawList->AddLine(p1 + pxi, p1 + py + pxi + pyi, s_palette[(i32) PaletteIndex::Background], 1.0f);
        }

        renderVerticals(lineStartScreenPos, drawList, boxSize, 0, color);
        renderTopHorizontal(lineStartScreenPos, drawList, boxSize, 0, color);

        ImVec2 p2 = lineStartScreenPos + ImVec2(0, verticalMargin + boxSize);
        drawList->AddLine(p1 + py, p2, color, 1.0f);
        drawList->AddLine(p1 + px + py, p2, color, 1.0f);
    }
}