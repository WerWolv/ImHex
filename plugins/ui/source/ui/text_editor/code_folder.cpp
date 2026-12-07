#include <ui/text_editor.hpp>
#include <pl/core/tokens.hpp>
#include <pl/core/token.hpp>
#include <wolv/utils/string.hpp>
#include <hex/helpers/logger.hpp>
#include <hex/helpers/file_attached_data.hpp>
#include <hex/api/content_registry/pattern_language.hpp>
#include <pl/core/lexer.hpp>
#include <pl/core/preprocessor.hpp>
#include <pl/api.hpp>

namespace hex::ui {
    using namespace pl::core;
    using Interval              = TextEditor::Interval;
    using Token                 = pl::core::Token;
    using Coordinates           = TextEditor::Coordinates;
    using CodeFold              = TextEditor::CodeFold;
    using Lines                 = TextEditor::Lines;
    using Line                  = TextEditor::Line;
    using Range                 = TextEditor::Range;
    using Blocks                = TextEditor::Blocks;
    using StringPair            = TextEditor::StringPair;

    void Lines::resetToTokenId(i32 &lineIndex, i32 &currentTokenId, Location &location) {
        m_curr = m_startToken + currentTokenId;
        location = m_curr->location;
        lineIndex = location.line - 1;
    }

    i32 Lines::findNextDelimiter(bool openOnly) {
        while (!peek(tkn::Separator::EndOfProgram)) {

            if (peek(tkn::Separator::LeftBrace) || peek(tkn::Separator::LeftBracket) || peek(tkn::Separator::LeftParenthesis) || peek(tkn::Operator::BoolLessThan))
                return getTokenId();
            if (!openOnly) {
                if (peek(tkn::Separator::RightBrace) || peek(tkn::Separator::RightBracket) || peek(tkn::Separator::RightParenthesis) || peek(tkn::Operator::BoolGreaterThan))
                    return getTokenId();
            }
            next();
        }
        return getTokenId();
    }

    void Lines::tokensFromSource() {

        m_source = getText();
        std::unique_ptr<pl::PatternLanguage> runtime = std::make_unique<pl::PatternLanguage>();
        auto internalSource = runtime->addVirtualSource(m_source,  pl::api::Source::DefaultSource, true);
        ContentRegistry::PatternLanguage::configureRuntime(*runtime, nullptr);
        auto lexer = runtime->getInternals().lexer.get();
        auto [tokens,errors] = lexer->lex(internalSource);
        if (tokens.has_value())
            m_tokens = std::move(tokens.value());
        else
            return;
        const u32 tokenCount = m_tokens.size();
        if (tokenCount == 0)
            return;
        m_startToken = SafeTokenIterator(m_tokens.begin(), m_tokens.end());
        loadFirstTokenIdOfLine();
        if (m_firstTokenIdOfLine.empty())
            return;
    }

    void Lines::saveCodeFoldStates(std::string path) {
        if (m_codeBlocks.m_blocks.empty()) {
            m_saveCodeFoldStateRequested = true;
            return;
        }
        i32 codeFoldIndex = 0;
        I32Vec closedFoldIncrements;
        for (auto key : m_codeBlocks.m_blocks) {
            if (!m_codeBlocks.m_ends.contains(key.m_end) || m_codeBlocks.m_ends[key.m_end] != key.m_start)
                continue;
            if (m_codeBlocks.m_state.contains(key) && !m_codeBlocks.m_state[key]) {
                closedFoldIncrements.push_back(codeFoldIndex);
                codeFoldIndex = 1;
            } else
                codeFoldIndex++;
        }
        std::string result;
        if (!closedFoldIncrements.empty()) {
            for (u32 i = 0; i < closedFoldIncrements.size(); ++i) {
                result += std::to_string(closedFoldIncrements[i]);
                if (i < closedFoldIncrements.size() - 1)
                    result += ",";
            }
        }
        hex::FileAttachedData<"closed_folds", std::string> closedFoldData;
        if (result.empty())
            closedFoldData.erase(path);
        else
           closedFoldData.get(path) = result;
    }

    void Lines::resetCodeFoldStates() {
        m_codeBlocks.m_state.clear();
        for (auto keyPair : m_codeBlocks.m_ends) {
            Range key(keyPair.second, keyPair.first);
            if (key == s_globalScope)
                continue;
            m_codeBlocks.m_state[key] = true;
        }
    }

    void Lines::applyCodeFoldStates(std::string path) {
        hex::FileAttachedData<"closed_folds", std::string> closedFoldData;

        std::string states = closedFoldData.get(path);

        i32 count;
        StringVector stringVector;
        if (states.empty())
            count = 0;
        else {
            stringVector = wolv::util::splitString(states, ",", true);
            count = stringVector.size();
        }
        if (count == 1 && stringVector[0].empty())
            return;
        I32Vec closedFoldIncrements(count);
        i32 value = 0;
        for (i32 i = 0; i < count; ++i) {
            auto stateStr = stringVector[i];
            std::from_chars(stateStr.data(), stateStr.data() + stateStr.size(), value);
            closedFoldIncrements[i] = value;
        }
        resetCodeFoldStates();
        auto codeFoldKeyIter = m_codeBlocks.m_blocks.begin();
        i32 closeFold = 0;
        for (auto closedFoldIncrement: closedFoldIncrements) {
            closeFold += closedFoldIncrement;
            if (closeFold < 0 || closeFold >= (i32) m_codeBlocks.m_blocks.size())
                continue;
            std::advance(codeFoldKeyIter, closedFoldIncrement);
            m_codeBlocks.m_state[*codeFoldKeyIter] = false;
        }
    }

    void Lines::flagsFromState() {
        Range entireFile(Coordinates(0, 0), Coordinates(size() - 1, m_unfoldedLines[size() - 1].maxColumn()));
        for (auto block: m_codeBlocks.m_blocks) {
            if (block == s_globalScope)
                continue;
            auto dc = m_codeBlocks.m_delimiterRanges[block];
            if (!entireFile.contains(dc))
                continue;

            bool isActionable = m_codeBlocks.m_actionable.contains(block) && m_codeBlocks.m_actionable[block];
            auto &lineStart = m_unfoldedLines[dc.m_start.m_line];
            auto &lineEnd = m_unfoldedLines[dc.m_end.m_line];
            auto startColIndex = lineCoordsIndex(dc.m_start);
            auto endColIndex = lineCoordsIndex(dc.m_end);

            Flags flagsStart(lineStart.m_flags[startColIndex]);
            Flags flagsEnd(lineEnd.m_flags[endColIndex]);
            flagsStart.m_delimiterFlags.setStart(true);
            flagsStart.m_delimiterFlags.setActionable(isActionable);
            flagsEnd.m_delimiterFlags.setStart(false);
            flagsEnd.m_delimiterFlags.setActionable(isActionable);
            if (m_codeBlocks.m_state.contains(block) && !m_codeBlocks.m_state[block]) {
                flagsStart.m_delimiterFlags.setOpen(false);
                flagsEnd.m_delimiterFlags.setOpen(false);
            } else {
                flagsStart.m_delimiterFlags.setOpen(true);
                flagsEnd.m_delimiterFlags.setOpen(true);
            }
            lineStart.m_flags[startColIndex] = flagsStart.operator u8();
            lineEnd.m_flags[endColIndex] = flagsEnd.operator u8();
        }
    }

    void Lines::syncBlockEnds() {
        auto index = firstMovedLineIndex();
        if (index != -1) {
            i32 lineIncrease = index - m_unfoldedLines[index].m_lineIndex;
            auto idx = m_unfoldedLines[index].m_lineIndex;

            Breakpoints breakpoints = std::move(m_breakpoints);
            for (auto breakpoint: breakpoints) {
                if ((i32) breakpoint >= idx) {
                    m_breakpoints.insert(breakpoint + lineIncrease);
                    m_breakPointsChanged = true;
                } else
                    m_breakpoints.insert(breakpoint);
            }

            auto blocks = std::move(m_codeBlocks.m_blocks);
            auto isBlockActionable = std::move(m_codeBlocks.m_actionable);
            auto delimiters = std::move(m_codeBlocks.m_delimiters);
            auto delimiterRanges = std::move(m_codeBlocks.m_delimiterRanges);
            auto state = std::move(m_codeBlocks.m_state);
            m_codeBlocks.clear();
            bool isActionable = false;
            bool blockState;
            StringPair blockDelimiters;
            Range blockDelimiterRange;
            StringPair globalDelimiters = {"", ""};
            for (auto block: blocks) {
                if (block == s_globalScope) {
                    m_codeBlocks.insert(s_globalScope, false, globalDelimiters, s_globalScope, this);
                } else {
                    isActionable = isBlockActionable[block];
                    blockState = state[block];
                    blockDelimiters = delimiters[block];
                    blockDelimiterRange = delimiterRanges[block];
                    CodeFold codeFold;
                    bool updateCodeFold = false;
                    if (block.m_end.m_line >= idx) {
                        if (m_codeFolds.contains(block)) {
                            m_codeFolds[block].moveFoldEnd(lineIncrease, m_charAdvance.y);
                            codeFold = m_codeFolds[block];
                            m_codeFolds.erase(block);
                            updateCodeFold = true;
                        }
                        if (block.m_end.m_line != s_globalScope.m_end.m_line) {
                            block.m_end.m_line += lineIncrease;
                            blockDelimiterRange.m_end.m_line += lineIncrease;
                        }
                    }

                    if (block.m_start.m_line >= idx) {
                        if (m_codeFolds.contains(block)) {
                            m_codeFolds[block].moveFoldStart(lineIncrease, m_charAdvance.y);
                            codeFold = m_codeFolds[block];
                            m_codeFolds.erase(block);
                            updateCodeFold = true;
                        }
                        block.m_start.m_line += lineIncrease;
                        blockDelimiterRange.m_start.m_line += lineIncrease;
                        if (updateCodeFold)
                            m_codeFolds[block] = codeFold;
                    } else  {
                        if (updateCodeFold)
                            m_codeFolds[block] = codeFold;
                    }
                    m_codeBlocks.insert(block, isActionable, blockDelimiters, blockDelimiterRange, this);
                    m_codeBlocks.m_state[block] = blockState;
                }
            }
            resetMovedLines(index);
            initializeCodeFolds(TextEditor::m_path);
        }
    }

    void Lines::stateFromFlags() {
        for (auto block: m_codeBlocks.m_blocks) {
            if (block == s_globalScope)
                continue;

            auto dc = m_codeBlocks.m_delimiterRanges[block];

            if (dc.m_start.m_line < 0 || dc.m_start.m_line >= size())
                continue;

            auto &line = m_unfoldedLines[dc.m_start.m_line];
            auto columnIndex = lineCoordsIndex(dc.m_start);

            if (columnIndex < 0 || columnIndex >= line.maxColumn())
                continue;
            Flags flags(line.m_flags[columnIndex]);

            m_codeBlocks.m_state[block] = flags.m_delimiterFlags.isOpen();
        }
    }


    void Lines::closeCodeFold(const Range &codeBlock, bool userTriggered) {
        float topRow = 0.0f;

        if (userTriggered) {
            topRow = m_topRow;
        }
        LineIndexToScreen lineIndexToScreen;
        bool needsDelimiter = m_codeBlocks.m_delimiterRanges[codeBlock].m_start != codeBlock.m_start;
        auto lineIter = m_lineIndexToScreen.begin();

        while (lineIter != m_lineIndexToScreen.end() && lineIter->first <= codeBlock.m_start.m_line) {
            lineIndexToScreen[lineIter->first] = lineIter->second;
            lineIter++;
        }
        auto startingXScreenCoordinate = foldedCoordsToScreen(lineCoordinates(0, 0)).x;
        float currentYScreenCoordinate = 0;

        if (needsDelimiter) {
            auto screenCoordinates = lineIter->second;
            auto &line = m_unfoldedLines[codeBlock.m_start.m_line];
            screenCoordinates.y = m_lineIndexToScreen[codeBlock.m_start.m_line].y;
            TrimMode trimMode = TrimMode::TrimBoth;
            auto row = lineIndexToRow(codeBlock.m_start.m_line);

            if (m_foldedLines.contains(row) && m_foldedLines[row].m_full.m_start.m_line == codeBlock.m_start.m_line)
                trimMode = TrimMode::TrimEnd;
            screenCoordinates.x = m_lineIndexToScreen[codeBlock.m_start.m_line].x + line.trim(trimMode).lineTextSize();
            lineIndexToScreen[lineIter->first] = screenCoordinates;
            lineIter++;
        }
        while (lineIter != m_lineIndexToScreen.end()) {

            if (lineIter->first >= codeBlock.m_end.m_line) {
                auto screenCoordinates = lineIter->second;
                if (lineIter->first == codeBlock.m_end.m_line && m_codeBlocks.m_delimiters.contains(codeBlock) && !s_delimiters.contains(m_codeBlocks.m_delimiters[codeBlock].first)) {
                    currentYScreenCoordinate = m_lineIndexToScreen[codeBlock.m_start.m_line].y;
                    lineIndexToScreen[lineIter->first] = ImVec2(-1, -1);
                    lineIter++;
                    continue;
                } else if (lineIter->first == codeBlock.m_end.m_line) {
                    auto &line = m_unfoldedLines[codeBlock.m_start.m_line];
                    screenCoordinates.y = m_lineIndexToScreen[codeBlock.m_start.m_line].y;
                    currentYScreenCoordinate = screenCoordinates.y;
                    TrimMode trim = TrimMode::TrimBoth;
                    auto row = lineIndexToRow(codeBlock.m_start.m_line);

                    if (m_foldedLines.contains(row) && m_foldedLines[row].m_full.m_start.m_line == codeBlock.m_start.m_line)
                        trim = TrimMode::TrimEnd;

                    screenCoordinates.x = m_lineIndexToScreen[codeBlock.m_start.m_line].x + line.trim(trim).lineTextSize() + Ellipsis.lineTextSize();

                    if (needsDelimiter) {
                        Line bracketLine("{");
                        screenCoordinates.x += bracketLine.lineTextSize();
                    }
                } else if (screenCoordinates != ImVec2(-1, -1)) {
                    if (lineIter->first > 0) {
                        i32 i = lineIter->first - 1;
                        while (i > 0 && lineIndexToScreen[i] == ImVec2(-1, -1))
                            i--;
                        currentYScreenCoordinate = lineIndexToScreen[i].y;
                    }
                    screenCoordinates.y = currentYScreenCoordinate;
                    if (screenCoordinates.x == startingXScreenCoordinate)
                        screenCoordinates.y += m_charAdvance.y;
                    currentYScreenCoordinate = screenCoordinates.y;
                }
                lineIndexToScreen[lineIter->first] = screenCoordinates;
            } else {
                lineIndexToScreen[lineIter->first] = ImVec2(-1, -1);
            }
            lineIter++;
        }
        m_lineIndexToScreen = std::move(lineIndexToScreen);

        if (m_codeBlocks.m_state.contains(codeBlock) && m_codeBlocks.m_state[codeBlock])
            m_codeBlocks.m_state[codeBlock] = false;
        bool found = false;
        FoldedLine currentFoldedLine;
        for (auto [row, foldedLine]: m_foldedLines) {

            if (!foldedLine.m_blocks.empty() && (codeBlock.m_start.m_line == foldedLine.m_blocks.back().m_end.m_line || codeBlock.m_end.m_line == foldedLine.m_blocks.front().m_start.m_line)) {
                foldedLine.insertCodeBlock(codeBlock);
                foldedLine.m_row = row;
                m_foldedLines.erase(row);
                m_foldedLines[row] = foldedLine;
                found = true;
                currentFoldedLine = m_foldedLines[row];
                break;
            } else if (codeBlock.contains(foldedLine.m_full)) {
                FoldedLine newFoldedLine(this);
                newFoldedLine.insertCodeBlock(codeBlock);
                m_foldedLines.erase(row);
                m_foldedLines[newFoldedLine.m_row] = newFoldedLine;
                found = true;
                currentFoldedLine = m_foldedLines[newFoldedLine.m_row];
            }
        }

        if (!found) {
            FoldedLine newFoldedLine(this);
            newFoldedLine.insertCodeBlock(codeBlock);

            if (m_foldedLines.contains(newFoldedLine.m_row)) {
                const auto &foldedLine = m_foldedLines[newFoldedLine.m_row];

                if (foldedLine.m_built) {
                    newFoldedLine.m_foldedLine = foldedLine.m_foldedLine;
                    newFoldedLine.m_ellipsisIndices = foldedLine.m_ellipsisIndices;
                    newFoldedLine.m_cursorPosition = foldedLine.m_cursorPosition;
                    newFoldedLine.m_built = true;
                }
            }
            m_foldedLines[newFoldedLine.m_row] = newFoldedLine;
            currentFoldedLine = m_foldedLines[newFoldedLine.m_row];
        }
        FoldedLines updatedFoldedLines;
        for (auto &[row, foldedLine] : m_foldedLines) {
            if (row > currentFoldedLine.m_row) {
                foldedLine.m_row -= (codeBlock.m_end.m_line - codeBlock.m_start.m_line);
                updatedFoldedLines[foldedLine.m_row] = foldedLine;
            } else {
                updatedFoldedLines[row] = foldedLine;
            }
        }
        m_foldedLines = std::move(updatedFoldedLines);
        if (userTriggered) {
            auto topLine = lineCoordinates( rowToLineIndex(topRow), 0);
            if (codeBlock.contains(topLine))
                m_topRowToSet = lineIndexToRow(codeBlock.m_start.m_line);
            else
                m_topRowToSet = topRow;
            m_setTopRow = true;
            m_saveCodeFoldStateRequested = true;
            m_globalRowMaxChanged = true;
        }
        m_foldedLines[currentFoldedLine.m_row].loadSegments();
    }

    void Lines::openCodeFold(const Range &key) {
        for (const auto& foldedLine : m_foldedLines) {
            for (auto foldKey : foldedLine.second.m_blocks) {
                if (foldKey.contains(key) && foldKey != key) {
                    m_codeBlocks.m_state[key] = true;
                    return;
                }
            }
        }

        LineIndexToScreen indicesToScreen;
        auto lineIter = m_lineIndexToScreen.begin();
        while (lineIter != m_lineIndexToScreen.end() && lineIter->first < key.m_start.m_line) {
            indicesToScreen[lineIter->first] = lineIter->second;
            lineIter++;
        }

        while (lineIter != m_lineIndexToScreen.end()) {
            if (lineIter->first + 1  > key.m_end.m_line) {
                auto sc = lineIter->second;
                if (sc != ImVec2(-1, -1))
                    sc.y += m_charAdvance.y * (key.m_end.m_line - key.m_start.m_line);
                indicesToScreen[lineIter->first] = sc;
            } else {
                auto sc = ImVec2(m_cursorScreenPosition.x + m_leftMargin, m_lineIndexToScreen[key.m_start.m_line-1].y + m_charAdvance.y*(lineIter->first + 1 - key.m_start.m_line));
                indicesToScreen[lineIter->first] = sc;
            }
            lineIter++;
        }
        m_lineIndexToScreen = std::move(indicesToScreen);
        if (m_codeBlocks.m_state.contains(key) && !m_codeBlocks.m_state[key]) {
            m_codeBlocks.m_state[key] = true;
        }
        i32 erasedRow = -1;
        for (auto &[row, foldedLine] : m_foldedLines) {
            if (std::any_of(foldedLine.m_blocks.begin(), foldedLine.m_blocks.end(), [key](const Range& currentKey) { return currentKey == key; })) {
                foldedLine.removeCodeBlock(key);
                if (foldedLine.m_blocks.empty()) {
                    m_foldedLines.erase(row);
                    erasedRow = row;
                }
                break;
            }
        }
        if (erasedRow != -1) {
            FoldedLines updatedFoldedLines;
            for (auto &[row, foldedLine] : m_foldedLines) {
                if (row > erasedRow) {
                    foldedLine.m_row += (key.m_end.m_line - key.m_start.m_line);
                    updatedFoldedLines[foldedLine.m_row] = foldedLine;
                } else {
                    updatedFoldedLines[row] = foldedLine;
                }
            }
            m_foldedLines = std::move(updatedFoldedLines);
        }
        m_saveCodeFoldStateRequested = true;
        m_globalRowMaxChanged = true;
    }

    void TextEditor::openCodeFoldAt(Coordinates line) {
        for (auto fold : m_lines.m_codeBlocks.m_blocks) {
            if (fold.contains(line) && m_lines.m_codeBlocks.m_state.contains(fold) && !m_lines.m_codeBlocks.m_state[fold]) {
                m_lines.openCodeFold(fold);
                if (m_lines.m_lineIndexToScreen[line.m_line] != ImVec2(-1.0f, -1.0f))
                    return;
            }
        }
    }

    template<typename T>
    T *Lines::getValue(const i32 index) {
        return const_cast<T*>(std::get_if<T>(&m_curr[index].value));
    }

    void Lines::next(i32 count) {
        if (count == 0)
            return;
        i32 id = getTokenId();

        if (count > 0)
            m_curr += std::min(count,static_cast<i32>(m_tokens.size() - id));
        else
            m_curr += -std::min(-count,id);

    }
    enum : u32 { Normal = 0, Not = 1 };

    bool Lines::begin() {
        m_originalPosition = m_curr;

        return true;
    }

    void Lines::partBegin() {
        m_partOriginalPosition = m_curr;
    }

    void Lines::reset() {
        m_curr = m_originalPosition;
    }

    void Lines::partReset() {
        m_curr = m_partOriginalPosition;
    }

    bool Lines::resetIfFailed(const bool value) {
        if (!value) reset();

        return value;
    }

    template<auto S>
    bool Lines::sequenceImpl() {
        if constexpr (S == Normal)
            return true;
        else if constexpr (S == Not)
            return false;
        else
            std::unreachable();
    }

    template<auto S>
    bool Lines::matchOne(const Token &token) {
        if constexpr (S == Normal) {
            if (!peek(token)) {
                partReset();
                return false;
            }

            next();
            return true;
        } else if constexpr (S == Not) {
            if (!peek(token))
                return true;

            next();
            partReset();
            return false;
        } else
            std::unreachable();
    }

    template<auto S>
    bool Lines::sequenceImpl(const auto &... args) {
        return (matchOne<S>(args) && ...);
    }


    template<auto S>
    bool Lines::sequence(const Token &token, const auto &... args) {
        partBegin();
        return sequenceImpl<S>(token, args...);
    }


    bool Lines::isValid() {
        Token token;
        try {
            token = m_curr[0];
        }
        catch (const std::out_of_range &e) {
            auto t = e.what();
            if (t == nullptr)
                return false;
            return false;
        }
        return isLocationValid(token.location);
    }

    bool Lines::peek(const Token &token, const i32 index) {
        if (!isValid())
            return false;
        i32 id = getTokenId();
        if (id+index < 0 || id+index >= (i32)m_tokens.size())
            return false;
        return m_curr[index].type == token.type && m_curr[index] == token.value;
    }

    bool Lines::isTokenIdValid(i32 tokenId) {
        return tokenId >= 0 && tokenId < (i32) m_tokens.size();
    }

    bool Lines::isLocationValid(Location location) {
        const pl::api::Source *source;
        try {
            source = location.source;
        } catch  (const std::out_of_range &e) {
            log::error("TextHighlighter::IsLocationValid: Out of range error: {}", e.what());
            return false;
        }
        if (source == nullptr)
            return false;
        return location > m_tokens.front().location && location < m_tokens.back().location;
    }

    void Lines::loadFirstTokenIdOfLine() {
        const u32 tokenCount = m_tokens.size();
        m_firstTokenIdOfLine.clear();
        u32 tokenId = 0;
        u32 lineIndex = m_tokens.at(tokenId).location.line - 1;
        if (tokenCount == 1 && lineIndex > 0)
            lineIndex--;
        const u32 count = size();
        m_firstTokenIdOfLine.resize(count, -1);
        m_firstTokenIdOfLine.at(lineIndex) = 0;
        tokenId++;
        constexpr auto commentType = pl::core::Token::Type::Comment;
        constexpr auto docCommentType = pl::core::Token::Type::DocComment;
        u32 currentLine = lineIndex;
        while (currentLine < count) {
            while (tokenId < tokenCount && (currentLine >= lineIndex)) {
                lineIndex = m_tokens.at(tokenId).location.line - 1;
                tokenId++;
            }
            if (tokenId > tokenCount - 1)
                break;
            if (tokenId > 0)
                tokenId--;
            auto type = m_tokens.at(tokenId).type;
            if ((type == docCommentType || type == commentType)) {
                auto *comment = std::get_if<pl::core::Token::Comment>(&(m_tokens.at(tokenId).value));
                auto *docComment = std::get_if<pl::core::Token::DocComment>(&(m_tokens.at(tokenId).value));
                if ((comment != nullptr && !comment->singleLine) || (docComment != nullptr && !docComment->singleLine)) {
                    auto commentTokenId = tokenId;
                    auto commentStartLine = m_tokens.at(tokenId).location.line - 1;
                    std::string value = m_tokens.at(tokenId).getFormattedValue();
                    auto commentEndLine = commentStartLine + std::count(value.begin(), value.end(), '\n');
                    for (u32 i = commentStartLine; i <= commentEndLine; i++) {
                        m_firstTokenIdOfLine.at(i) = commentTokenId;
                    }
                    lineIndex = commentEndLine;
                } else
                    m_firstTokenIdOfLine.at(lineIndex) = tokenId;
            } else
                m_firstTokenIdOfLine.at(lineIndex) = tokenId;
            tokenId++;
            currentLine = lineIndex;
        }

        if (tokenCount > 0 && (u32) m_firstTokenIdOfLine.back() != tokenCount - 1)
            m_firstTokenIdOfLine.push_back(tokenCount - 1);

    }

    pl::core::Location Lines::getLocation(i32 tokenId) {

        if (tokenId >= (i32) m_tokens.size())
            return Location::Empty();
        return m_tokens[tokenId].location;
    }

    i32 Lines::getTokenId(TextEditor::SafeTokenIterator tokenIterator) {
        auto start = m_tokens.data();
        auto m_start = &tokenIterator.front();
        auto m_end = &tokenIterator.back();
        if (m_start < start || start > m_end) {
            log::warn("Lines::getTokenId: iterator out of range");
            return -1;
        }
        return m_start - start;
    }

    i32 Lines::getTokenId() {
        auto start = m_tokens.data();
        auto m_start = &m_curr.front();
        auto m_end = &m_curr.back();
        if (m_start < start || start > m_end) {
            log::warn("iterator out of range");
            return -1;
        }
        return m_start - start;
    }

// Get the token index for a given location.
    i32 Lines::getTokenId(pl::core::Location location) {
        if (location == m_tokens.at(0).location)
            return 0;
        if (location == m_tokens.back().location)
            return (i32) m_tokens.size() - 1;

        if (!isLocationValid(location))
            return -1;
        i32 line1 = location.line - 1;
        i32 line2 = nextValidLineIndex(line1);
        auto tokenCount = m_tokens.size();
        i32 lineCount = m_firstTokenIdOfLine.size();
        if (line1 < 0 || line1 >= lineCount || tokenCount == 0)
            return -1;
        i32 tokenStart = m_firstTokenIdOfLine[line1];
        i32 tokenEnd = tokenCount - 1;
        if (line2 < lineCount && line2 >= 0)
            tokenEnd = m_firstTokenIdOfLine[line2] - 1;

        if (tokenStart == -1 || tokenEnd == -1 || tokenStart >= (i32) tokenCount)
            return -1;

        for (i32 i = tokenStart; i <= tokenEnd; i++) {
            auto location2 = m_tokens[i].location;
            if (location2.column <= location.column && location2.column + location2.length >= location.column)
                return i;
        }
        return -1;
    }

    Interval Lines::getTokenInterval(Range range) {
        range.m_start.m_line = mod(range.m_start.m_line, size());
        auto lineIndex = range.m_start.m_line;

        while (lineIndex < size() && m_firstTokenIdOfLine[lineIndex] == -1)
            lineIndex++;
        i32 startTokenId = m_firstTokenIdOfLine[lineIndex];
        while (startTokenId < (i32) m_tokens.size() && Coordinates(m_tokens[startTokenId].location) < range.m_start)
            startTokenId++;
        startTokenId = std::clamp(startTokenId, 0, (i32) m_tokens.size() - 1);

        range.m_end.m_line = mod(range.m_end.m_line, size());
        lineIndex = range.m_end.m_line;

        while (lineIndex < size() && m_firstTokenIdOfLine[lineIndex] == -1)
            lineIndex++;
        i32 endTokenId = m_firstTokenIdOfLine[lineIndex];
        while (endTokenId < (i32) m_tokens.size() && Coordinates(m_tokens[endTokenId].location) < range.m_end)
            endTokenId++;
        endTokenId++;

        endTokenId = std::clamp(endTokenId, 0, (i32) m_tokens.size() - 1);

        return{startTokenId, endTokenId};
    }

    i32 Lines::nextValidLineIndex(i32 lineIndex, i32 from) {
        lineIndex = mod(lineIndex, (i32) m_firstTokenIdOfLine.size());
        auto currentTokenId = m_firstTokenIdOfLine[lineIndex];
        if (from == 0 && currentTokenId != -1)
            return lineIndex;
        i32 i = from;
        while (lineIndex + i < (i32)m_firstTokenIdOfLine.size() &&
               (m_firstTokenIdOfLine[lineIndex + i] == currentTokenId || m_firstTokenIdOfLine[lineIndex + i] == (i32) 0xFFFFFFFF))
            i++;
        return i + lineIndex;
    }

    i32 Lines::previousValidLineIndex(i32 lineIndex, i32 from) {
        lineIndex = mod(lineIndex, (i32) m_firstTokenIdOfLine.size());
        auto currentTokenId = m_firstTokenIdOfLine.at(lineIndex);
        i32 i = from;
        while (i <= lineIndex && lineIndex < (i32) m_firstTokenIdOfLine.size() &&
               (m_firstTokenIdOfLine.at(lineIndex - i) == currentTokenId || m_firstTokenIdOfLine.at(lineIndex - i) == (i32) 0xFFFFFFFF))
            i++;
        return lineIndex - i;
    }

    bool CodeFold::isDetected() {
        if (m_lines == nullptr)
            return false;
        return m_lines->m_codeFoldHighlighted == m_block;
    }

    ImRect Lines::getBoxForRow(u32 row) {
        auto boxSize = m_charAdvance.x + (((u32) m_charAdvance.x % 2) ? 2.0f : 1.0f);
        auto lineStartScreenPos = getLineStartScreenPos(0,row);
        ImVec2 lineNumberStartScreenPos = ImVec2(m_lineNumbersStartPos.x + m_lineNumberFieldWidth, lineStartScreenPos.y);
        ImVec2 lowerLeft = lineNumberStartScreenPos - ImVec2((boxSize - 1) / 2, 0);
        ImVec2 upperRight = lineNumberStartScreenPos + ImVec2((boxSize - 1) / 2, m_charAdvance.y);
        return {lowerLeft, upperRight};
    }

    void CodeFold::callback() {
        if (isOpen())
            close();
        else
            open();
    }

    bool CodeFold::startHovered() {
        return m_codeFoldStartCursorBox.trigger();
    }

    bool CodeFold::endHovered() {
        if (isOpen())
            return m_codeFoldEndCursorBox.trigger();
        return false;
    }

    bool CodeFold::isOpen() const {
        if (m_lines == nullptr)
            return false;
        if (m_lines->m_codeBlocks.m_state.contains(m_block))
            return m_lines->m_codeBlocks.m_state[m_block];
        return true;
    }

    void CodeFold::open() {
        if (m_lines == nullptr)
            return;
        m_lines->openCodeFold(m_block);
    }

    void CodeFold::close() {
        if (m_lines == nullptr)
            return;
        m_lines->closeCodeFold(m_block, true);
    }

    void CodeFold::moveFoldStart(float lineCount, float lineHeight) {
        shiftBoxVertically(lineCount, lineHeight);
        m_codeFoldStartCursorBox.shiftBoxVertically(lineCount, lineHeight);
        m_block.m_start.m_line += (i32) lineCount;
    }

    void CodeFold::moveFoldEnd(float lineCount, float lineHeight) {
        m_codeFoldEndActionBox.shiftBoxVertically(lineCount, lineHeight);
        m_codeFoldEndCursorBox.shiftBoxVertically(lineCount, lineHeight);
        m_block.m_end.m_line += (i32) lineCount;
    }

    void clearCodeFolds();

    bool Lines::skipParenthesis() {

        if (sequence(tkn::Separator::LeftParenthesis)) {
            i32 depth = 1;
            while (!peek(tkn::Separator::EndOfProgram)) {
                if (sequence(tkn::Separator::LeftParenthesis))
                    ++depth;
                else if (peek(tkn::Separator::RightParenthesis)) {
                    depth--;
                    if (depth == 0)
                        return true;
                    next();
                } else
                    next();
            }
        }
        return false;
    }

    Interval Lines::findFoldInTokenInterval(Interval tokenInterval, std::string &delimiter) {
        Interval result = InvalidInterval;
        auto tokenStart = SafeTokenIterator(m_tokens.begin(), m_tokens.end());

        bool foundKeyword = false;
        bool foundComment = false;
        m_curr = tokenStart + tokenInterval.m_start;
        while (tokenInterval.m_end >= getTokenId()) {
            if (peek(tkn::Separator::EndOfProgram))
                return InvalidInterval;
            if (result.m_start = getTokenId(); result.m_start < 0)
                return InvalidInterval;

            while (true) {
                const auto *docComment = const_cast<Token::DocComment *>(getValue<Token::DocComment>(0));
                const auto *comment = const_cast<Token::Comment *>(getValue<Token::Comment>(0));
                const auto *directive = const_cast<Token::Directive *>(getValue<Token::Directive>(0));
                const auto *keyword = const_cast<Token::Keyword *>(getValue<Token::Keyword>(0));

                if ((docComment != nullptr || comment != nullptr) && getTokenId() == m_firstTokenIdOfLine.at(m_curr->location.line - 1)) {
                    if (foundKeyword)
                        break;
                    if ((docComment != nullptr && docComment->singleLine) || (comment != nullptr && comment->singleLine)) {
                        foundComment = true;
                        if (docComment != nullptr)
                            delimiter = "///";
                        else
                            delimiter = "//";
                        next();
                    } else {
                        if (foundComment)
                            break;
                        if (docComment != nullptr) {
                            if (docComment->global)
                                delimiter = "/*!";
                            else
                                delimiter = "/**";
                        } else
                            delimiter = "/*";
                        return {result.m_start, result.m_start};
                    }
                } else if (((directive != nullptr && *directive == Token::Directive::Include) || (keyword != nullptr && *keyword == Token::Keyword::Import)) && getTokenId() == m_firstTokenIdOfLine.at(m_curr->location.line - 1)) {
                    if (foundComment)
                        break;
                    foundKeyword = true;
                    if (directive != nullptr)
                        delimiter = "#include";
                    else
                        delimiter = "import";
                    i32 lineIndex = m_curr->location.line - 1;
                    auto nextIndex = nextValidLineIndex(lineIndex);
                    if (nextIndex == lineIndex || nextIndex == -1)
                        break;
                    auto tokenId = m_firstTokenIdOfLine.at(nextIndex);
                    next(tokenId - getTokenId());
                } else
                    break;
            }
            if (foundKeyword || foundComment) {
                auto currentId = getTokenId();
                if (peek(tkn::Separator::EndOfProgram) || (currentId > 0 && currentId < (i32) m_tokens.size())) {
                    next(-1);
                    if (result.m_end = getTokenId(); result.m_end < 0)
                        return InvalidInterval;

                    return result;
                } else
                    return InvalidInterval;
            }
            next();
        }
        return InvalidInterval;
    }

    Interval Lines::findBlockInTokenInterval(Interval tokenInterval, std::string &delimiterStart, std::string &delimiterEnd, Range &delimiterRange) {
        auto result = InvalidInterval;
        auto tokenStart = SafeTokenIterator(m_tokens.begin(), m_tokens.end());

        bool foundKeyword;
        m_curr = tokenStart + tokenInterval.m_start;
        while (tokenInterval.m_end >= getTokenId()) {
            if (peek(tkn::Separator::EndOfProgram))
                return InvalidInterval;

            if (const auto *keyword = const_cast<Token::Keyword *>(getValue<Token::Keyword>(0)); keyword != nullptr) {
                foundKeyword = false;
                if (*keyword == Token::Keyword::If) {
                    delimiterStart = "if";
                    foundKeyword = true;
                } else if (*keyword == Token::Keyword::For) {
                    delimiterStart = "for";
                    foundKeyword = true;
                } else if (*keyword == Token::Keyword::While) {
                    delimiterStart = "while";
                    foundKeyword = true;
                }
                if (foundKeyword) {
                    delimiterRange.m_start = Coordinates(m_curr->location);
                    next();
                    if (!skipParenthesis() || getTokenId() > tokenInterval.m_end || peek(tkn::Separator::EndOfProgram))
                        return InvalidInterval;
                } else if (*keyword == Token::Keyword::Else) {
                    delimiterStart = "else";
                    delimiterRange.m_start = Coordinates(m_curr->location);
                    if (peek(tkn::Keyword::If, 1)) {
                        next(2);
                        if (!skipParenthesis() || getTokenId() > tokenInterval.m_end || peek(tkn::Separator::EndOfProgram))
                            return InvalidInterval;
                        else
                            foundKeyword = true;
                    } else
                        foundKeyword = true;
                }
                if (foundKeyword) {
                    if (result.m_start = getTokenId(); result.m_start < 0)
                        return InvalidInterval;
                    if (!peek(tkn::Separator::LeftBrace, 1)) {
                        auto coord = Coordinates(m_tokens[result.m_start].location);
                        auto columnIndex = lineCoordsIndex(delimiterRange.m_start);
                        auto line = m_unfoldedLines[delimiterRange.m_start.m_line];
                        line.m_flags[columnIndex] = s_startOpenNotActionable.operator u8() + (line.m_flags[columnIndex] & 0x0F);
                        next();
                        auto endCoords = s_globalScope.m_end;
                        for (auto block : m_codeBlocks.m_blocks) {
                            if (block.contains(coord, Include::Start)) {
                                endCoords = block.m_end;
                                break;
                            }
                        }
                        if (endCoords == s_globalScope.m_end) {
                            for (auto [start, end]: m_codeBlocks.m_starts) {
                                Range block = {start, end};
                                if (!block.contains(coord, Include::Start) && start > coord) {
                                    endCoords = {start.m_line, 0};
                                    break;
                                }
                            }
                        }

                        while (!peek(tkn::Separator::Semicolon) && Coordinates(m_curr->location) < endCoords && !peek(tkn::Separator::EndOfProgram))
                            next();

                        if (peek(tkn::Separator::Semicolon)) {
                            auto tokenId = getTokenId();
                            result.m_end = tokenId;
                            delimiterRange.m_end = Coordinates(m_tokens[tokenId].location);
                            columnIndex = lineCoordsIndex(delimiterRange.m_end);
                            line = m_unfoldedLines[delimiterRange.m_end.m_line];
                            line.m_flags[columnIndex] = s_endOpenNotActionable.operator u8() + (line.m_flags[columnIndex] & 0x0F);
                            delimiterEnd = "\n";
                            return result;
                        } else {
                            result.m_end = result.m_start;
                            return result;
                        }
                    }
                }
            }
            next();
        }
        return InvalidInterval;
    }

    Coordinates Lines::findOpenComment(Coordinates from) {
        Coordinates result = Invalid;
        auto selection = Range(from, lineCoordinates(-1,-1));
        auto text = getRange(selection);
        auto idx = text.find("/*");
        while (idx != std::string::npos) {
            result = stringIndexCoords(idx, text) + from;
            auto tokenId = getTokenId(Location(m_tokens.front().location.source, result.m_line + 1, result.m_column + 1, 1));
            if (tokenId < 0 || tokenId >= (i32) m_tokens.size())
                return result;
            auto token = m_tokens[tokenId];
            if (token.type == pl::core::Token::Type::Comment || token.type == pl::core::Token::Type::DocComment || token.type == pl::core::Token::Type::String) {
                result = Invalid;
                idx = text.find("/*", idx + token.location.length);
            } else
                return result;
        }
        return result;
    }

    Coordinates Lines::findCommentEndCoord(i32 tokenId) {
        Coordinates result = Invalid;
        auto save = m_curr;
        std::string commentText;
        m_curr = SafeTokenIterator(m_tokens.begin(), m_tokens.end()) + tokenId;
        auto location = m_curr->location;
        bool singleLine = false;
        if (peek(tkn::Literal::Comment)) {
            auto comment = getValue<Token::Comment>(0);
            if (comment != nullptr) {
                commentText = comment->comment;
                singleLine = comment->singleLine;
            } else {
                m_curr = save;
                return result;
            }
        } else if (peek(tkn::Literal::DocComment)) {
            auto comment = getValue<Token::DocComment>(0);
            if (comment != nullptr) {
                commentText = comment->comment;
                singleLine = comment->singleLine;
            } else {
                m_curr = save;
                return result;
            }
        }

        if (singleLine) {
            m_curr = save;
            return {(i32) (location.line - 1), (i32) (location.column + location.length - 2)};
        }
        auto vectorString = wolv::util::splitString(commentText, "\n");
        size_t lineCount = vectorString.size();
        auto endColumn = (lineCount == 1) ? location.column + location.length - 1 : vectorString.back().length() + 1;
        m_curr = save;
        return {(i32)(location.line + lineCount - 2), (i32)endColumn};
    }

//comments imports and includes
    Blocks Lines::nonActionableFolds(BlockDelimiters &delimiters, Interval tokenInterval, bool localSearch) {
        Blocks result;
        auto size = m_tokens.size();
        if (size == 0)
            return result;

        if (!localSearch) {
            tokenInterval.m_start = 0;
            tokenInterval.m_end = size - 1;
        }

        while (true) {
            bool isCommentBlock = false;
            std::string delimiter;

            auto fold = findFoldInTokenInterval(tokenInterval, delimiter);

            if (fold == InvalidInterval)
                break;

            Range block;
            block.m_start = Coordinates(m_tokens[fold.m_start].location);

            if (fold.m_end == fold.m_start) {
                block.m_end = findCommentEndCoord(fold.m_start);
                isCommentBlock = true;
            } else
                block.m_end = Coordinates(m_tokens[fold.m_end].location);

            if (!block.isSingleLine()) {
                if (isCommentBlock) {
                    for (auto codeBlock : m_codeBlocks.m_blocks) {
                        if (block.contains(codeBlock) && m_codeBlocks.m_state.contains(codeBlock) && !m_codeBlocks.m_state[codeBlock])
                            m_codeBlocks.m_closedFoldsInNotActionable.insert(codeBlock);
                    }
                }
                result.insert(block);
                delimiters[block] = {delimiter, s_delimiterMap[delimiter]};
            }

            if (fold.m_end >= tokenInterval.m_end)
                break;
            tokenInterval.m_start = fold.m_end + 1;
        }
        Coordinates from;
        if (localSearch)
            from = Coordinates(m_tokens[tokenInterval.m_start].location);
        else
            from = Coordinates(0, 0);

        auto blockStart = findOpenComment(from);
        if (blockStart != Invalid) {
            auto block = Range(blockStart, Coordinates(s_largestI32, 0));
            for (auto codeBlock : m_codeBlocks.m_blocks) {
                if (block.contains(codeBlock) && m_codeBlocks.m_state.contains(codeBlock) && !m_codeBlocks.m_state[codeBlock])
                    m_codeBlocks.m_closedFoldsInNotActionable.insert(codeBlock);
            }
            result.insert(block);
        }
        return result;
    }


    Blocks Lines::deactivatedFolds() {
        Blocks result;
        std::vector<Range> deactivated = getDeactivatedBlocks();
        for (auto block : deactivated) {

            result.insert(block);
            for (auto codeBlock: m_codeBlocks.m_blocks) {
                if (block.contains(codeBlock) && m_codeBlocks.m_state.contains(codeBlock) && !m_codeBlocks.m_state[codeBlock])
                    m_codeBlocks.m_closedFoldsInNotActionable.insert(codeBlock);
            }
        }
        return result;
    }

    //if, for, while, else
    void Lines::nonActionableIndentBlocks(Interval tokenInterval, bool localSearch) {
        auto size = m_tokens.size();
        if (size == 0)
            return;

        if (!localSearch) {
            tokenInterval.m_start = 0;
            tokenInterval.m_end = size - 1;
        }
        Range delimiterRange;
        StringPair delimiters;
        while (true) {
            auto indentTokenInterval = findBlockInTokenInterval(tokenInterval, delimiters.first, delimiters.second, delimiterRange);

            if (indentTokenInterval != InvalidInterval) {

                Range indentRange;
                indentRange.m_start = Coordinates(m_tokens[indentTokenInterval.m_start].location);

                if (indentTokenInterval.m_end == indentTokenInterval.m_start) {
                    indentRange.m_end = Coordinates(s_largestI32, 0);
                    delimiterRange.m_end = Coordinates(s_largestI32, 0);
                } else
                    indentRange.m_end = Coordinates(m_tokens[indentTokenInterval.m_end].location);

                if (!indentRange.isSingleLine()) {
                    if (indentTokenInterval.m_end == indentTokenInterval.m_start)
                        m_codeBlocks.m_terminated[indentRange] = false;
                    m_codeBlocks.insert(indentRange, false, delimiters, delimiterRange, this);
                }
            }

            if (indentTokenInterval.m_end >= tokenInterval.m_end)
                break;
            if (indentTokenInterval.m_end == tokenInterval.m_start)
                indentTokenInterval.m_end++;
            tokenInterval.m_start = indentTokenInterval.m_end;
        }

    }

    void Lines::insertCodeBlock(i32 start, i32 end, i32 limit, const std::string &delimiters) {
        Range result = {Invalid, Invalid};
        Coordinates first;
        if (start < 0 || end < start || limit < end || (i32) m_tokens.size() < limit)
            return;
        Range delimiterRange = {Invalid, Invalid};
        auto tokenStart = SafeTokenIterator(m_tokens.begin() + start, m_tokens.end());
        auto tokenEnd = SafeTokenIterator(m_tokens.begin() + end, m_tokens.end());
        if (!s_openDelimiters.contains(delimiters[0]) || (delimiters.size() > 1 && !s_closeDelimiters.contains(delimiters[1])))
            return;
        m_curr = tokenStart;
        const Token openDelimiter = s_delimiterTokens[delimiters[0]].first;
        const Token closeDelimiter = s_delimiterTokens[delimiters[0]].second;
#ifndef IMHEX_TESTS
        if (!peek(openDelimiter) || !m_curr->location.source->mainSource)
#else
        if (!peek(openDelimiter))
#endif
            return;

        if (start > 0) {
            Location location1 = m_curr->location;
            delimiterRange.m_start = Coordinates(location1);
            m_unfoldedLines[delimiterRange.m_start.m_line].m_flags[lineCoordsIndex(delimiterRange.m_start)] = s_startOpen.operator u8();
            if (delimiters[0] == '<')
                m_unfoldedLines[delimiterRange.m_start.m_line].m_colors[lineCoordsIndex(delimiterRange.m_start)] = (char) PaletteIndex::Separator;
            Location location2;
            auto save = m_curr;
            while (peek(tkn::Literal::Comment, -1) || peek(tkn::Literal::DocComment, -1)) {
                if (getTokenId() == 0)
                    break;
                next(-1);
            }
            next(-1);
            if (openDelimiter.value == tkn::Separator::LeftParenthesis.value) {
                if (const auto *separator2 = const_cast<Token::Separator *>(getValue<Token::Separator>(0)); separator2 != nullptr && (*separator2 == Token::Separator::Semicolon || *separator2 == Token::Separator::LeftBrace || *separator2 == Token::Separator::RightBrace)) {
                    m_curr = save;
                    location2 = m_curr->location;
                } else {
                    location2 = m_curr->location;
                    m_curr = save;
                }
            } else {
                location2 = m_curr->location;
                m_curr = save;
            }
            if (location1.line != location2.line) {
                Coordinates coord(location2);
                first = coord + Coordinates(0, location2.length);
            } else
                first = Coordinates(location1);
        } else
            first = Coordinates(m_curr->location);

        m_curr = tokenEnd;
#ifndef  IMHEX_TESTS
        if (!m_curr->location.source->mainSource)
            return;
#endif
        if (peek(closeDelimiter))  {
            result.m_end = Coordinates(m_curr->location);
            delimiterRange.m_end = result.m_end;
            m_unfoldedLines[result.m_end.m_line].m_flags[lineCoordsIndex(result.m_end)] = s_endOpen.operator u8();
            if (delimiters[1] == '>')
                m_unfoldedLines[result.m_end.m_line].m_colors[lineCoordsIndex(result.m_end)] = (char) PaletteIndex::Separator;

        } else {
            if (peek(tkn::Separator::EndOfProgram)) {
                result.m_end = Coordinates(s_largestI32, 0);
                delimiterRange.m_end = result.m_end;
            } else {
                if (getTokenId() + 1 != limit)
                    return;
                else {
                    result.m_end = Coordinates(s_largestI32, 0);
                    delimiterRange.m_end = result.m_end;
                }
            }
        }
        result.m_start = first;

        if (!result.isSingleLine() && result.m_start != Invalid && result.m_end != Invalid && result.m_end != InvalidEndCoordinates) {
            std::pair<std::string, std::string> delimitersPair;
            if (delimiters.size() == 1)
                delimitersPair = {std::string(1, delimiters[0]), std::string()};
            else
                delimitersPair = {std::string(1, delimiters[0]), std::string(1, delimiters[1])};
            m_codeBlocks.insert(result, true, delimitersPair, delimiterRange, this);

        }

    }

    void Lines::advanceToNextLine(i32 &lineIndex, i32 &currentTokenId, Location &location) {
        i32 tempLineIndex;
        if (tempLineIndex = nextValidLineIndex(lineIndex); lineIndex == tempLineIndex) {
            lineIndex++;
            currentTokenId = -1;
            location = Location::Empty();
            return;
        }
        lineIndex = tempLineIndex;
        currentTokenId = m_firstTokenIdOfLine[lineIndex];
        m_curr = m_startToken + currentTokenId;
        location = m_curr->location;
    }

    void Lines::incrementTokenId(i32 &lineIndex, i32 &currentTokenId, Location &location) {
        if (m_tokens.empty() || currentTokenId < 0)
            return;

        if (currentTokenId + 1 < (i32) m_tokens.size()) {
            currentTokenId++;
            m_curr = m_startToken + currentTokenId;
            location = m_curr->location;
            lineIndex = location.line - 1;
        }
    }

    void Lines::moveToStringIndex(i32 stringIndex, i32 &currentTokenId, Location &location) {
        auto curr = m_curr;
        i32 tempTokenId;
        auto &line = (*this)[location.line - 1];
        while (stringIndex > line.columnIndex(m_curr->location.column) + (i32) m_curr->location.length && m_curr->location.line == location.line)
            next();
        if (peek(tkn::Separator::EndOfProgram))
            return;

        if (tempTokenId = getTokenId(); tempTokenId < 0) {
            m_curr = curr;
            location = curr->location;
        } else {
            location = m_curr->location;
            currentTokenId = tempTokenId;
        }
    }

    std::pair<i32, char> Lines::findBlockDelimiters(Interval tokenInterval, bool isOpenFound) {
        char nullDelimiter = '\0';
        auto tokenStart = SafeTokenIterator(m_tokens.begin(), m_tokens.end());
        const i32 from = tokenInterval.m_start;
        const i32 tokenCount = tokenInterval.m_end + 1;
        std::pair<i32, char> result = std::make_pair(tokenCount - 1, nullDelimiter);
        if (from >= tokenCount || tokenCount == 0)
            return result;
        m_curr = tokenStart + from;
        Location location = m_curr->location;
        i32 lineIndex = location.line - 1;
        std::string delimiters, openDelimiter, closeDelimiter;
        i32 currentTokenId = from;
        auto line = (*this)[lineIndex];
        if (isOpenFound) {
            delimiters = s_openDelimiters + s_closeDelimiters;
            if (auto columnIndex = line.m_chars.find_first_of(s_delimiters, location.column - 1); columnIndex != std::string::npos) {
                openDelimiter = line[static_cast<u64>(columnIndex)];
                if (size_t idx = s_delimiters.find(openDelimiter); idx != std::string::npos && currentTokenId < (i32) m_tokens.size())
                    closeDelimiter = s_delimiters[idx + 1];
                else
                    return result;
            } else
                return result;
            currentTokenId++;
            next();
            lineIndex = m_curr->location.line - 1;
        } else
            delimiters = s_openDelimiters;

        while (currentTokenId < tokenCount - 1) {
            if (currentTokenId = findNextDelimiter(!isOpenFound); !peek(tkn::Separator::EndOfProgram)) {
                if (currentTokenId < 0) {
                    return result;
                }
                line = (*this)[m_curr->location.line - 1];
                std::string currentChar = std::string(1, line[static_cast<u64>(m_curr->location.column - 1)]);
                location = m_curr->location;

                if (auto idx = delimiters.find(currentChar); idx != std::string::npos) {
                    if (isOpenFound && currentChar == closeDelimiter) {
                        return std::make_pair(currentTokenId, closeDelimiter[0]);
                    } else {
                        if (idx == 3 || (isOpenFound && idx == 7)) {
                            if (currentTokenId == 0) return result;
                            next(-1);
                            if (at(Coordinates(m_curr->location), Line::LinePart::Colors, LineType::Unfolded) != (char) PaletteIndex::UserDefinedType) {
                                next(2);
                                if (peek(tkn::Separator::EndOfProgram, -1))
                                    return result;
                                if (currentTokenId = getTokenId(); currentTokenId < 0)
                                    return result;

                                resetToTokenId(lineIndex, currentTokenId, location);
                                continue;
                            }
                        }
                        if (idx < 4) {
                            auto start = currentTokenId;
                            auto end = findBlockDelimiters({currentTokenId, tokenCount - 1}, true);
                            std::string value = currentChar;
                            if (end.second != nullDelimiter)
                                value += end.second;

                            insertCodeBlock(start, end.first, tokenCount, value);

                            if (currentTokenId = getTokenId(tokenStart + end.first); currentTokenId < 0 || currentTokenId >= (i32) m_tokens.size())
                                return result;

                            incrementTokenId(lineIndex, currentTokenId, location);
                        } else
                            return result;
                    }
                } else
                    return result;

            } else
                return result;

        }
        return result;
    }

    void Lines::findIndentBlocks() {
        Range block = {Coordinates(0, 0), lineCoordinates(-1,-1)};
        findIndentBlocksLocally(block);
    }

    void Lines::findIndentBlocksLocally(Range block) {
        findDelimiters(block, true);
        setIndentBlocks();
        validateCodeBlocks();
    }

    void Lines::findDelimiters(Range block, bool searchLocally) {
        tokensFromSource();
        BlockDelimiters delimiters;
        StringPair globalDelimiters = {"", ""};
        Interval tokenInterval = {0, (i32) m_tokens.size() - 1};
        m_codeBlocks.insert(s_globalScope, false, globalDelimiters, s_globalScope, this);
        Blocks deactivated;
        if (searchLocally)
            tokenInterval = getTokenInterval(block);
        m_codeBlocks.m_closedFoldsInNotActionable.clear();
        auto nonActionable = nonActionableFolds(delimiters, tokenInterval, searchLocally);
        deactivated = deactivatedFolds();
        Blocks closedFoldsInBlockComment;
        BlockDelimiterRanges delimiterRanges;
        if (!m_codeBlocks.m_closedFoldsInNotActionable.empty()) {
            for (auto fold : m_codeBlocks.m_closedFoldsInNotActionable) {
                closedFoldsInBlockComment.insert(fold);
                delimiters[fold] = m_codeBlocks.m_delimiters[fold];
                delimiterRanges[fold] = m_codeBlocks.m_delimiterRanges[fold];
            }
        }
        auto state = m_codeBlocks.m_state;
        if (!searchLocally)
            m_codeBlocks.clear();
        for (auto fold : nonActionable) {
            StringPair delimiterPair = delimiters[fold];
            m_codeBlocks.insert(fold, false, delimiterPair,fold, this);
            if (state.contains(fold))
                m_codeBlocks.m_state[fold] = state[fold];
            m_codeBlocks.m_terminated[fold] = true;
        }

        for (auto fold : closedFoldsInBlockComment) {
            m_codeBlocks.insert(fold, true, delimiters[fold], delimiterRanges[fold], this);
            m_codeBlocks.m_state[fold] = false;
        }

        for (auto fold : deactivated) {
            Range delimiterRange;
            StringPair delimiterPair = getDeactivatedDelimiters(fold, delimiterRange);
            m_codeBlocks.insert(fold, false, delimiterPair, delimiterRange, this);
            bool isOpen = true;
            if (state.contains(fold)) {
                m_codeBlocks.m_state[fold] = state[fold];
                isOpen = state[fold];
            }
            auto &lineStart = m_unfoldedLines[fold.m_start.m_line];
            Flags startFlag(lineStart.m_flags[lineCoordsIndex(fold.m_start)]);
            if (!startFlag.m_delimiterFlags.isDelimiter()) {
                if (isOpen)
                    startFlag.m_delimiterFlags.m_value = DelimiterValues::StartOpenNotActionable;
                else
                    startFlag.m_delimiterFlags.m_value = DelimiterValues::StartClosedNotActionable;
                startFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::DirectiveDeactivated;
                lineStart.m_flags[lineCoordsIndex(fold.m_start)] = startFlag.operator u8();
            }

            if (fold.m_end.m_line == s_largestI32) {
                m_codeBlocks.m_terminated[fold] = false;
            } else {
                auto &lineEnd = m_unfoldedLines[fold.m_end.m_line];
                Flags endFlag(lineEnd.m_flags[lineCoordsIndex(fold.m_end)]);
                m_codeBlocks.m_terminated[fold] = true;
                if (!endFlag.m_delimiterFlags.isDelimiter()) {
                    if (isOpen)
                        endFlag.m_delimiterFlags.m_value = DelimiterValues::EndOpenNotActionable;
                    else
                        endFlag.m_delimiterFlags.m_value = DelimiterValues::EndClosedNotActionable;
                    endFlag.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::DirectiveDeactivated;
                    lineEnd.m_flags[lineCoordsIndex(fold.m_end)] = endFlag.operator u8();
                }
            }
        }

        findBlockDelimiters(tokenInterval, false);
        nonActionableIndentBlocks(tokenInterval, searchLocally);
        for (auto codeBlock : m_codeBlocks.m_blocks) {
            if (state.contains(codeBlock))
                m_codeBlocks.m_state[codeBlock] = state[codeBlock];
        }
    }

    void Lines::setIndentBlocks() {
        Blocks nonTerminatedBlocks;
        auto blocks = std::move(m_codeBlocks.m_blocks);
        for (auto block : blocks) {
            if (!isBlockTerminated(block) || block.m_end.m_line == s_largestI32)
                nonTerminatedBlocks.insert(block);
            else
                m_codeBlocks.m_blocks.insert(block);
        }

        for (Range nonTerminated: nonTerminatedBlocks) {
            if (nonTerminated == s_globalScope) {
                m_codeBlocks.m_blocks.insert(nonTerminated);
                continue;
            }
            bool added = false;
            for (Range terminated: m_codeBlocks.m_blocks) {
                if (terminated == s_globalScope)
                    continue;
                if (terminated.contains(nonTerminated.m_start)) {
                    if (nonTerminated.m_end == terminated.m_end) {
                        m_codeBlocks.m_blocks.insert(nonTerminated);
                    } else {
                        bool actionable = m_codeBlocks.m_actionable.contains(nonTerminated) && m_codeBlocks.m_actionable[nonTerminated];
                        m_codeBlocks.m_terminated.erase(nonTerminated);
                        m_codeBlocks.m_actionable.erase(nonTerminated);
                        auto delimiters = m_codeBlocks.m_delimiters[nonTerminated];
                        auto delimiterRange = m_codeBlocks.m_delimiterRanges[nonTerminated];
                        m_codeBlocks.m_delimiters.erase(nonTerminated);
                        m_codeBlocks.m_delimiterRanges.erase(nonTerminated);
                        nonTerminated.m_end = terminated.m_end;
                        m_codeBlocks.m_terminated[nonTerminated] = false;
                        m_codeBlocks.insert(nonTerminated, actionable, delimiters, delimiterRange, this);
                    }
                    added = true;
                    break;
                }
            }
            if (!added) {
                m_codeBlocks.m_blocks.insert(nonTerminated);
                m_codeBlocks.m_terminated[nonTerminated] = false;
            }
        }



        StringPair globalDelimiters = {"", ""};
        m_codeBlocks.insert(s_globalScope, false, globalDelimiters, s_globalScope, this);
    }

    StringPair Lines::getDeactivatedDelimiters(const Range &block, Range &delimiterRange) {
        StringPair delimiters;
        Range preRange = {{0,0}, block.m_start};
        Range postRange = {{0,0}, lineCoordinates(-1,-1)};
        auto preText = getRange(preRange);
        auto postText = getRange(postRange);
        auto preIdx = preText.rfind("#if", stringCoordsIndex(block.m_start, postText));
        auto postIdx = postText.find("#endif", preIdx);
        if (preIdx != std::string::npos) {
            if (preText[preIdx + 3] == 'n')
                delimiters.first = "#ifndef";
            else
                delimiters.first = "#ifdef";
            delimiterRange.m_start = stringIndexCoords(preIdx, preText);
        }

        if (postIdx != std::string::npos) {
            delimiters.second = "#endif";
            delimiterRange.m_end = stringIndexCoords(postIdx, postText);
        } else {
            delimiters.second = "#endif";
            delimiterRange.m_end = {s_largestI32, 0};
        }

        return delimiters;
    }

    void Lines::setAllCodeFolds(std::string path) {
        syncBlockEnds();
        updateLineInfo();
        findDelimiters();
        setIndentBlocks();
        initializeCodeFolds(path);
    }

    void TextEditor::CodeBlocks::insertInBlocksContained(const Range &what, const Range &where) {
        bool inserted = false;
        for (auto &block: m_contained[where]) {
            if (block.contains(what, Include::Both)) {
                insertInBlocksContained(what, block);
                inserted = true;
                break;
            }
        }
        if (!inserted)
            m_contained[where].insert(what);
    }

    void TextEditor::CodeBlocks::setBlocksContained() {
        m_contained.clear();
        Blocks toProcess = m_blocks;
        toProcess.erase(std::prev(toProcess.end()));

        while (!toProcess.empty()) {
            Range currentBlock = *std::prev(toProcess.end());
            toProcess.erase(std::prev(toProcess.end()));

            Blocks toDelete;
            for (auto block: toProcess | std::views::reverse) {
                if (!currentBlock.contains(block, Include::None))
                    break;
                insertInBlocksContained(block, currentBlock);
                toDelete.insert(block);
            }
            insertInBlocksContained(currentBlock, s_globalScope);

            for (auto block: toDelete)
                toProcess.erase(block);

        }
    }

    Range TextEditor::CodeBlocks::insertBlockLine(i32 lineIndex) {
        Coordinates inserted = {lineIndex, 0};
        for (auto &block : m_blocks) {
            if (block.contains(inserted, Include::Both) && block != s_globalScope) {
                auto delimiter = m_delimiters[block].first;
                if (delimiter == "if" || delimiter == "for" || delimiter == "while" || delimiter == "else" ) {
                    return m_delimiterRanges[block];
                }
                return block;
            }
        }

        return InvalidRange;
    }

    Range Lines::insertOrRemoveBlockLines(Interval lineInterval, bool insert) {
        Interval interval = lineInterval;
        if (!insert) {
            interval.m_start = mod(lineInterval.m_start, size());
            interval.m_end = mod(lineInterval.m_end, size());
        }
        Range insertedRemoved = {{interval.m_start, 0}, {interval.m_end, m_unfoldedLines[interval.m_end].maxColumn()}};
        for (auto &block : m_codeBlocks.m_blocks) {
            if (block.contains(insertedRemoved, Include::Both) && block != s_globalScope) {
                auto delimiter = m_codeBlocks.m_delimiters[block].first;
                if (delimiter == "if" || delimiter == "for" || delimiter == "while" || delimiter == "else" ) {
                    return m_codeBlocks.m_delimiterRanges[block];
                }
                return block;
            }
        }

        if (insert)
            return insertedRemoved;
        return InvalidRange;
    }

    void TextEditor::CodeBlocks::remove(const Range &block) {
        m_blocks.erase(block);
        m_ends.erase(block.m_end);
        m_starts.erase(block.m_start);
        m_state.erase(block);
        m_startsLineMap.erase(block.m_start.m_line);
        m_endsLineMap.erase(block.m_end.m_line);
        m_terminated.erase(block);
        m_actionable.erase(block);
        m_delimiters.erase(block);
        m_delimiterRanges.erase(block);
    }

    TextEditor::CodeBlocks::CodeBlock TextEditor::CodeBlocks::get(const Range &block) {
        CodeBlock result;
        if (m_blocks.contains(block)) {
            result.m_block = block;
            result.m_state = m_state[block];
            result.m_delimiters = m_delimiters[block];
            result.m_isClosed = m_terminated[block];
            result.m_isActionable = m_actionable[block];
        }
        return result;
    }

    void TextEditor::CodeBlocks::insert(const CodeBlock &block) {
        m_blocks.insert(block.m_block);
        m_ends[block.m_block.m_end] = block.m_block.m_start;
        m_starts[block.m_block.m_start] = block.m_block.m_end;
        m_state[block.m_block] = block.m_state;
        m_delimiters[block.m_block] = block.m_delimiters;
        m_terminated[block.m_block] = block.m_isClosed;
        m_actionable[block.m_block] = block.m_isActionable;
        m_startsLineMap.insert(std::make_pair(block.m_block.m_start.m_line,block.m_block.m_start));
        m_endsLineMap.insert(std::make_pair(block.m_block.m_end.m_line,block.m_block.m_end));
        m_delimiterRanges[block.m_block] = block.m_delimiterRange;
    }

    void TextEditor::CodeBlocks::insert(const Range &blockToInsert, bool isActionable, StringPair delimiters, Range delimiterRange, Lines *lines) {
        if (blockToInsert.m_start.m_line >= blockToInsert.m_end.m_line)
            return;

        if (blockToInsert.m_end != s_globalScope.m_end) {

            for (auto block: m_blocks) {
                if (block == blockToInsert || blockToInsert.interleaves(block, Include::None))
                    return;
            }
        }

        if (m_starts.contains(blockToInsert.m_start)) {
            if (m_starts[blockToInsert.m_start] != blockToInsert.m_end) {
                auto existingBlock = Range(blockToInsert.m_start, m_starts[blockToInsert.m_start]);
                remove(existingBlock);
                insert(blockToInsert, isActionable, delimiters, delimiterRange, lines);
                return;
            } else
                return;
        }

        if (m_startsLineMap.contains(blockToInsert.m_start.m_line)) {
            auto pair = m_startsLineMap.equal_range(blockToInsert.m_start.m_line);
            for (auto start = pair.first; start != pair.second; start++) {
                auto existingBlock = Range(start->second, m_starts[start->second]);
                if (blockToInsert.contains(existingBlock) && m_starts[start->second] == blockToInsert.m_end) {
                    if (start->second.m_column == blockToInsert.m_start.m_column)
                        return;
                    else {
                        remove(existingBlock);
                        insert(blockToInsert, isActionable, delimiters, delimiterRange, lines);
                        return;
                    }
                }
            }
        }

        if (m_endsLineMap.contains(blockToInsert.m_end.m_line)) {
            auto pair = m_endsLineMap.equal_range(blockToInsert.m_end.m_line);
            for (auto end = pair.first; end != pair.second; end++) {
                auto existingBlock = Range(m_ends[end->second], end->second);
                if (blockToInsert.contains(existingBlock) && m_ends[end->second] == blockToInsert.m_start) {
                    if (end->second.m_column == blockToInsert.m_end.m_column)
                        return;
                    else {
                        remove(existingBlock);
                        insert(blockToInsert, isActionable, delimiters, delimiterRange, lines);
                        return;
                    }
                }
            }
        }

        auto block = blockToInsert;
        if (block.m_end != s_globalScope.m_end)
            m_starts[block.m_start] = block.m_end;
        else {
            for (auto currentBlock: m_blocks) {
                if (currentBlock.contains(block.m_start, Include::Start) && currentBlock != s_globalScope) {
                    //if (currentBlock.m_end <= block.m_start)
                      //  return;
                    block.m_end = currentBlock.m_end;
                    break;
                }
            }
        }
        m_blocks.insert(block);
        m_actionable[block] = isActionable;

        if (m_ends.contains(block.m_end))
            m_terminated[block] = false;
        else {
            if (block.m_end != s_globalScope.m_end) {
                m_ends[block.m_end] = block.m_start;
                m_terminated[block] = true;
            } else if (block != s_globalScope) {
                m_starts[block.m_start] = block.m_end;
                m_terminated[block] = false;
            }
        }
        if (m_starts.contains(block.m_start) && m_starts[block.m_start] == block.m_end)
            m_startsLineMap.insert(std::make_pair(block.m_start.m_line, block.m_start));
        if (m_ends.contains(block.m_end) && m_ends[block.m_end] == block.m_start)
            m_endsLineMap.insert(std::make_pair(block.m_end.m_line, block.m_end));
        m_delimiters[block] = delimiters;
        m_delimiterRanges[block] = delimiterRange;
        if (block == s_globalScope)
            return;
    }

    void TextEditor::CodeBlocks::relocateEnd(const Range &block, const Coordinates &newEnd, bool isStart) {
        if (!m_blocks.contains(block) || block.m_start == newEnd || block.m_end == newEnd)
            return;
        auto delimiters = m_delimiters[block];
        auto delimiterRange = m_delimiterRanges[block];
        auto state = m_state[block];
        auto isClosed = m_terminated[block];
        auto isActionable = m_actionable[block];
        Range newBlock;
        if (isStart)
            newBlock = Range(newEnd, block.m_end);
        else
            newBlock = Range(block.m_start, newEnd);
        remove(block);
        insert(newBlock, isActionable, delimiters, delimiterRange, nullptr);
        m_terminated[newBlock] = isClosed;
        m_state[newBlock] = state;
    }

    void Lines::setCdeFoldMaps() {
        m_codeBlocks.m_startsLineMap.clear();
        m_codeBlocks.m_endsLineMap.clear();
        m_codeBlocks.m_starts.clear();
        m_codeBlocks.m_ends.clear();
        for (auto foldInterval: m_codeBlocks.m_blocks) {
            if (!m_codeBlocks.m_starts.contains(foldInterval.m_start))
                m_codeBlocks.m_starts[foldInterval.m_start] = foldInterval.m_end;
            if (!m_codeBlocks.m_ends.contains(foldInterval.m_end))
                m_codeBlocks.m_ends[foldInterval.m_end] = foldInterval.m_start;
            m_codeBlocks.m_startsLineMap.insert(std::make_pair(foldInterval.m_start.m_line, foldInterval.m_start));
            m_codeBlocks.m_endsLineMap.insert(std::make_pair(foldInterval.m_end.m_line, foldInterval.m_end));
        }
    }

    i32 TextEditor::getCodeFoldLevel(i32 line) const {
        return std::count_if(m_lines.m_codeBlocks.m_blocks.begin(), m_lines.m_codeBlocks.m_blocks.end(), [line](const Range &key) {
            return key.m_start.m_line <= line && key.m_end.m_line >= line;
        });
    }

    void TextEditor::codeFoldCollapse(i32 level, bool recursive, bool all) {

        for (const auto& [block, codeFold]: m_lines.m_codeFolds) {
            if (block.containsLine(m_lines.m_state.m_cursorPosition.m_line) || all) {
                if (getCodeFoldLevel(block.m_start.m_line) >= level || level == 0) {
                    if (m_lines.m_codeBlocks.m_state.contains(block) && m_lines.m_codeBlocks.m_state[block]) {
                        m_lines.m_codeBlocks.m_state[block] = false;
                        m_lines.m_saveCodeFoldStateRequested = true;
                    }
                    if (recursive) {
                        for (const auto &k: m_lines.m_codeBlocks.m_blocks) {
                            if (block.contains(k) && m_lines.m_codeBlocks.m_state.contains(k) && m_lines.m_codeBlocks.m_state[k]) {
                                m_lines.m_codeBlocks.m_state[k] = false;
                                m_lines.m_saveCodeFoldStateRequested = true;
                            }
                        }
                    }
                    if (!all) {
                        break;
                    }
                }
            }

        }
        m_lines.m_globalRowMaxChanged = true;
    }

    void TextEditor::codeFoldExpand(i32 level, bool recursive, bool all) {
        for (const auto &[key, codeFold]: m_lines.m_codeFolds) {
            if (key.containsLine(m_lines.m_state.m_cursorPosition.m_line) || all) {
                if (getCodeFoldLevel(key.m_start.m_line) >= level || level == 0) {
                    if (m_lines.m_codeBlocks.m_state.contains(key) && !m_lines.m_codeBlocks.m_state[key]) {
                        m_lines.m_codeBlocks.m_state[key] = true;
                        m_lines.m_saveCodeFoldStateRequested = true;
                    }
                    if (recursive) {
                        for (const auto &k: m_lines.m_codeBlocks.m_blocks) {
                            if (key.contains(k) && m_lines.m_codeBlocks.m_state.contains(k) && !m_lines.m_codeBlocks.m_state[k]) {
                                m_lines.m_codeBlocks.m_state[k] = true;
                                m_lines.m_saveCodeFoldStateRequested = true;
                            }
                        }
                    }
                    if (!all) {
                        break;
                    }
                }
            }
        }
        m_lines.m_globalRowMaxChanged = true;
    }

    std::string::size_type Line::isFoldStart() const {
        return part(LinePart::DelimiterFlags).find_first_of(s_blockStart);
    }

    std::string::size_type Line::isFoldEnd() const {
        return part(LinePart::DelimiterFlags).find_first_of(s_blockEnd);
    }

    bool Line::isFoldEndPoint() const {
        return isFoldStart() != std::string::npos || isFoldEnd() != std::string::npos;
    }

    bool Lines::isBlank(i32 lineIndex) const {
        if (lineIndex < 0 || lineIndex >= size())
            return false;
        return m_leadingLineSpaces[lineIndex] == (i32)m_unfoldedLines[lineIndex].m_chars.size();
    }
}