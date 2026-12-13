#include <algorithm>
#include <ui/text_editor.hpp>
#include <hex/helpers/logger.hpp>

namespace hex::ui {
    using Palette   = TextEditor::Palette;
    using Ranges    = TextEditor::Ranges;
    using Lines     = TextEditor::Lines;
    using Line      = TextEditor::Line;
    using StringPair = TextEditor::StringPair;
    using LanguageDefinition     = TextEditor::LanguageDefinition;
    using CommentDirectiveValues = Line::TabCommentDirectiveValues;

    extern Palette s_paletteBase;

    void TextEditor::setEnableHighlighting(bool enable) {
        m_lines.m_colorizerEnabled = enable;
    }

    void TextEditor::setEnableSemanticHighlighting(bool enable) {
        m_lines.m_semanticHighlighting = enable;
    }

    void TextEditor::Line::setNeedsUpdate(bool needsUpdate) {
        m_colorized = m_colorized && !needsUpdate;
    }

    TextEditor::PaletteIndex Lines::getColorIndexFromFlags(Flags flags) {

        switch (flags.m_tabCommentDirectiveFlags.m_value) {
            case (TabCommentDirectiveValues::GlobalDocComment)     : return PaletteIndex::GlobalDocComment;
            case (TabCommentDirectiveValues::BlockDocComment)      : return PaletteIndex::DocBlockComment;
            case (TabCommentDirectiveValues::LineDocComment)       : return PaletteIndex::DocComment;
            case (TabCommentDirectiveValues::BlockComment)         : return PaletteIndex::BlockComment;
            case (TabCommentDirectiveValues::LineComment)          : return PaletteIndex::Comment;
            case (TabCommentDirectiveValues::DirectiveDirective)   : return PaletteIndex::Directive;
            case (TabCommentDirectiveValues::DirectiveArgument)    : return PaletteIndex::PreprocIdentifier;
            case (TabCommentDirectiveValues::DirectiveDeactivated) : return PaletteIndex::PreprocessorDeactivated;
            default                                             : return PaletteIndex::Default;
        }
    }

    template<class InputIt1, class InputIt2, class BinaryPredicate>
    bool equals(InputIt1 first1, InputIt1 last1, InputIt2 first2, InputIt2 last2, BinaryPredicate p) {
        for (; first1 != last1 && first2 != last2; ++first1, ++first2) {
            if (!p(*first1, *first2))
                return false;
        }
        return first1 == last1 && first2 == last2;
    }

    void TextEditor::setNeedsUpdate(i32 line, bool needsUpdate) {
        if (line < m_lines.size())
            m_lines.m_unfoldedLines[line].setNeedsUpdate(needsUpdate);
    }

    void TextEditor::setColorizedLine(i64 line, const std::string &tokens, bool colorsChanged) {
        if (line < m_lines.size()) {
            auto &lineTokens = m_lines.m_unfoldedLines[line].m_colors;
            if (lineTokens.size() != tokens.size()) {
                lineTokens.resize(tokens.size());
                std::ranges::fill(lineTokens, 0x00);
            }
            bool needsUpdate = false;
            for (u64 i = 0; i < tokens.size(); ++i) {
                if (tokens[i] != lineTokens[i]) {
                    lineTokens[i] = tokens[i];
                    needsUpdate = colorsChanged;
                }
            }
            setNeedsUpdate(line, needsUpdate);
        }
    }

    Ranges Lines::getDeactivatedBlocks() {
        Ranges deactivatedBlocks;
        if (isEmpty())
            return deactivatedBlocks;
        for (i32 i = 0; i < size(); ++i) {
            Flags flagStart(m_unfoldedLines[i].m_flags[0]);
            if (!m_unfoldedLines[i].empty() && flagStart.m_tabCommentDirectiveFlags.isDeactivatedDirective()) {
                i32 j = i + 1;
                while ( i > 0 && isBlank(i - 1))
                    i--;
                bool found = false;
                for (; j < size(); j++) {
                    Flags flagEnd(m_unfoldedLines[j].m_flags[0]);
                    if (!m_unfoldedLines[j].empty() && !flagEnd.m_tabCommentDirectiveFlags.isDeactivatedDirective()) {
                        deactivatedBlocks.push_back({{i, 0}, {j - 1, 0}});
                        i = j;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    deactivatedBlocks.push_back({{i, 0},{s_largestI32, 0}});
                    break;
                }
            }
        }
        return deactivatedBlocks;
    }

    void Lines::colorizeRange(bool force) {

        if (isEmpty())
            return;

        std::string id;
        if (m_languageDefinition.m_tokenize == nullptr) {
            m_languageDefinition.m_tokenize = [](strConstIter, strConstIter, strConstIter &, strConstIter &, PaletteIndex &) { return false; };
            log::warn("Syntax highlighting tokenize callback is nullptr");
            return;
        }
        i32 linesSize = size();
        for (i32 i = 0; i < linesSize; ++i) {
            auto &line = m_unfoldedLines[i];
            auto size = line.size();

            if (line.m_colors.size() != size) {
                line.m_colors.resize(size, 0);
                line.m_colorized = false;
            }

            if ((line.m_colorized || line.empty()) && !force)
                continue;

            auto last = line.end();

            auto first = line.begin();
            line.m_colorized = true;
            for (auto current = first; (current - first) < (i64)size;) {
                strConstIter token_begin;
                strConstIter token_end;
                PaletteIndex token_color = PaletteIndex::Default;

                bool hasTokenizeResult = m_languageDefinition.m_tokenize(current.m_charsIter, last.m_charsIter, token_begin, token_end, token_color);

                if (!hasTokenizeResult)
                    current = current + 1;
                else {
                    auto token_offset = token_begin - first.m_charsIter;
                    current = first + token_offset;
                    Flags flags(line.m_flags[token_offset]);
                    u64 token_length = token_end - token_begin;
                    if (flags.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::NotATabCommentDirectiveFlag) {
                        if (token_color == PaletteIndex::Identifier) {
                            id.assign(token_begin, token_end);

                            if (m_languageDefinition.m_keywords.contains(id))
                                token_color = PaletteIndex::Keyword;
                            else if (m_languageDefinition.m_identifiers.contains(id))
                                token_color = PaletteIndex::BuiltInType;
                            else if (id == "$")
                                token_color = PaletteIndex::GlobalVariable;
                        } else if (flags.m_delimiterFlags.isDelimiter()) {
                            if (flags.m_delimiterFlags.isActive()) {
                                token_color = PaletteIndex::WarningText;
                                line.m_colorized = false;
                            } else
                                token_color = PaletteIndex::Separator;
                        }
                    }

                    if (token_color != PaletteIndex::Identifier || *current.m_colorsIter == static_cast<char>(PaletteIndex::Identifier) ||
                            (token_color == PaletteIndex::Identifier && *current.m_colorsIter == static_cast<char>(PaletteIndex::Default))) {
                        if (token_offset + token_length > line.m_colors.size()) {
                            auto colors = line.m_colors;
                            line.m_colors.resize(token_offset + token_length, static_cast<char>(PaletteIndex::Default));
                            std::ranges::copy(colors, line.m_colors.begin());
                        }
                        try {
                            char colorToSet = static_cast<char>(token_color);
                            line.m_colors.replace(token_offset, token_length, token_length, colorToSet);
                        } catch (const std::exception &e) {
                            fmt::print(stderr, "Error replacing color: {}\n", e.what());
                            return;
                        }
                    }
                    current = current + token_length;
                }
            }
            line.m_colorized = true;
        }
    }

    void Lines::setFlags(bool force) {
        if (isEmpty())
            return;

        auto endLine = size();
        auto commentStartLine = endLine;
        auto commentStartIndex = 0;
        auto withinGlobalDocComment = false;
        auto withinBlockDocComment = false;
        auto withinString = false;
        auto withinBlockComment = false;
        auto withinNotDef = false;
        u64 currentIndex;
        auto commentLength = 0;
        auto matchedDelimiter = false;
        auto commentStartProcessed = false;
        auto closingComment = false;

        std::vector<bool> ifDefs;
        ifDefs.push_back(true);
        m_defines.emplace_back("__IMHEX__");
        Range currentBlock;
        for (i32 currentLine = 0; currentLine < endLine; currentLine++) {
            if (!m_unfoldedLines[currentLine].m_colorized && !m_unfoldedLines[currentLine].empty()) {
                bool foundBlock = false;
                for (auto &block: m_codeBlocks.m_blocks) {
                    if (m_codeBlocks.m_delimiterRanges[block].containsLine(currentLine, Include::Both) && block != s_globalScope) {
                        currentBlock = m_codeBlocks.m_delimiterRanges[block];
                        foundBlock = true;
                        break;
                    }
                }
                if (foundBlock) {
                    currentBlock.m_start.m_line = mod(currentBlock.m_start.m_line, size());
                    currentBlock.m_end.m_line = mod(currentBlock.m_end.m_line, size());
                    for (i32 i = currentBlock.m_start.m_line; i <= currentBlock.m_end.m_line; ++i)
                        m_unfoldedLines[i].m_colorized = false;
                    currentLine = currentBlock.m_end.m_line;
                }
            }
        }

        for (i32 currentLine = 0; currentLine < endLine; currentLine++) {

            auto &line = m_unfoldedLines[currentLine];
            auto lineLength = line.size();

            if (line.m_flags.size() != lineLength) {
                line.m_flags.resize(lineLength, 0);
                line.m_colorized = false;
            }


            auto withinSingleLineComment = false;
            auto isDelimiter = false;
            Flags tempFlags;
            auto withinSingleLineDocComment = false;
            auto withinPreproc = false;
            auto firstChar = true;   // there is no other non-whitespace characters in the line before
            currentIndex = 0;
            if (line.m_colorized && !force)
                continue;

            auto setGlyphFlags = [&]() {


                Line::TabCommentDirectiveValue tabCommentDirectiveValue;
                Line::DelimiterValue delimiterFlag;
                auto tabFlag = tempFlags.m_tabCommentDirectiveFlags.m_value;
                bool withinTab = tabFlag == Line::TabCommentDirectiveValues::TabFiller || tabFlag == Line::TabCommentDirectiveValues::TabStart;
                bool withinDefault = true;
                auto checkColor = [&](bool withinType, TabCommentDirectiveValues flagValueToAssign) -> bool {
                    if (withinType) {
                        tabCommentDirectiveValue.m_value = flagValueToAssign;
                        return true;
                    }
                    return false;
                };
                if (checkColor(withinSingleLineComment, TabCommentDirectiveValues::LineComment) ||
                    checkColor(withinSingleLineDocComment, TabCommentDirectiveValues::LineDocComment) ||
                    checkColor(withinBlockComment, TabCommentDirectiveValues::BlockComment) ||
                    checkColor(withinGlobalDocComment, TabCommentDirectiveValues::GlobalDocComment) ||
                    checkColor(withinBlockDocComment, TabCommentDirectiveValues::BlockDocComment) ||
                    checkColor(withinNotDef, TabCommentDirectiveValues::DirectiveDeactivated) ||
                    checkColor(withinPreproc, TabCommentDirectiveValues::DirectiveDirective) ||
                    checkColor(withinTab, tabFlag) ||
                    checkColor(withinDefault, TabCommentDirectiveValues::NotATabCommentDirectiveFlag)) {
                    // already handled in checkColor
                }

                if (isDelimiter)
                    delimiterFlag.m_value = tempFlags.m_delimiterFlags.m_value;
                else
                    delimiterFlag.m_value = DelimiterValues::NotADelimiterFlag;

                Flags flags(delimiterFlag, tabCommentDirectiveValue);
                auto currentFlag = line.m_flags[currentIndex];
                if (currentFlag != flags.operator u8()) {
                    line.m_colorized = false;
                    line.m_flags[currentIndex] = flags.operator u8();
                }

            };

            while (currentIndex < lineLength) {

                char c = line[currentIndex];

                tempFlags = Flags(line.m_flags[currentIndex]);
                if ((tempFlags.m_delimiterFlags.isActive())) {
                    Coordinates toCheck;
                    if (m_matchedDelimiter.m_nearIsStart)
                        toCheck = m_matchedDelimiter.m_nearCursor;
                    else
                        toCheck = m_matchedDelimiter.m_matched;

                    if (!m_matchedDelimiter.isActive() || toCheck != Coordinates(currentLine, currentIndex)) {
                        tempFlags.m_delimiterFlags.setActive(false);//removeValue(DelimiterFlagValues::ActiveMask);
                        line.m_flags[currentIndex] = tempFlags.operator u8();
                    } else
                        matchedDelimiter = true;
                }

                isDelimiter = tempFlags.m_delimiterFlags.isDelimiter();

                if (isspace(c))
                    line.m_colors[currentIndex] = (char) PaletteIndex::Default;


                if (c != m_languageDefinition.m_preprocChar && !isspace(c))
                    firstChar = false;

                bool isComment = (commentStartLine < currentLine || (commentStartLine == currentLine && commentStartIndex <= (i64) currentIndex));

                // Preprocessor directive handling
                if (firstChar && c == m_languageDefinition.m_preprocChar && !isComment && !withinSingleLineComment && !withinSingleLineDocComment && !withinString) {
                    auto preprocIndex = currentIndex + 1;
                    std::string directive;
                    while (preprocIndex < lineLength && !isspace(line[preprocIndex])) {
                        directive += line[preprocIndex];
                        preprocIndex++;
                    }

                    Flags directiveFlags;
                    if (directive == "endif" && !ifDefs.empty()) {
                        directiveFlags.m_delimiterFlags.m_value = tempFlags.m_delimiterFlags.m_value;
                        ifDefs.pop_back();
                        withinNotDef = !ifDefs.empty() ? !ifDefs.back() : false;
                    }

                    directiveFlags.m_tabCommentDirectiveFlags.m_value = withinNotDef ? TabCommentDirectiveValues::DirectiveDeactivated : TabCommentDirectiveValues::DirectiveDirective;
                    line.m_flags[currentIndex] = directiveFlags.operator u8();

                    if (!withinNotDef)
                        withinPreproc = true;
                    preprocIndex = currentIndex + 1;

                    directiveFlags.m_delimiterFlags.m_value = DelimiterValues::NotADelimiterFlag;

                    while (preprocIndex < lineLength && !isspace(line[preprocIndex])) {
                        line.m_flags[preprocIndex] = directiveFlags.operator u8();
                        preprocIndex++;
                    }

                    while (preprocIndex < lineLength && isspace(line[preprocIndex]))
                        preprocIndex++;


                    if (directive != "endif") {
                        std::string identifier;
                        directiveFlags.m_tabCommentDirectiveFlags.m_value = withinNotDef ? TabCommentDirectiveValues::DirectiveDeactivated : TabCommentDirectiveValues::DirectiveArgument;
                        while (preprocIndex < lineLength && !isspace(line[preprocIndex])) {
                            line.m_flags[preprocIndex] = directiveFlags.operator u8();
                            identifier += line[preprocIndex];
                            preprocIndex++;
                        }
                        auto definesBegin = m_defines.begin();
                        auto definesEnd = m_defines.end();
                        if (directive == "define") {
                            if (!identifier.empty() && !withinNotDef && std::find(definesBegin, definesEnd, identifier) == definesEnd)
                                m_defines.push_back(identifier);
                        } else if (directive == "undef") {
                            if (!identifier.empty() && !withinNotDef)
                                m_defines.erase(std::remove(definesBegin, definesEnd, identifier), definesEnd);
                        } else if (directive == "ifdef") {
                            directiveFlags.m_tabCommentDirectiveFlags.m_value = withinNotDef ? TabCommentDirectiveValues::DirectiveDeactivated : TabCommentDirectiveValues::DirectiveArgument;
                            directiveFlags.m_delimiterFlags.m_value = DelimiterValues::StartOpenNotActionable;
                            line.m_flags[currentIndex] = directiveFlags.operator u8();
                            if (!withinNotDef) {
                                bool isConditionMet = std::find(definesBegin, definesEnd, identifier) != definesEnd;
                                ifDefs.push_back(isConditionMet);
                            } else
                                ifDefs.push_back(false);
                        } else if (directive == "ifndef") {
                            directiveFlags.m_tabCommentDirectiveFlags.m_value = TabCommentDirectiveValues::DirectiveDirective;
                            directiveFlags.m_delimiterFlags.m_value = DelimiterValues::StartOpenNotActionable;
                            line.m_flags[currentIndex] = directiveFlags.operator u8();
                            if (!withinNotDef) {
                                bool isConditionMet = std::find(definesBegin, definesEnd, identifier) == definesEnd;
                                ifDefs.push_back(isConditionMet);
                            } else
                                ifDefs.push_back(false);
                        }
                    }

                    currentIndex = preprocIndex;
                    continue;
                }

                if (c == '\"' && !withinPreproc && !withinNotDef && !isComment && !withinSingleLineComment && !withinSingleLineDocComment) {
                    line.m_flags[currentIndex] = 0;
                    while (currentIndex < lineLength) {
                        currentIndex++;
                        c = line[currentIndex];
                        line.m_flags[currentIndex] = 0;
                        if (c == '\\') {
                            currentIndex++;
                            line.m_flags[currentIndex] = 0;
                        }
                        if (c == '\"') {
                            line.m_flags[currentIndex] = 0;
                            currentIndex++;
                            break;
                        }
                    }
                    continue;
                } else {
                    auto pred = [](const char &a, const char &b) { return a == b; };

                    auto compareForth = [&](const std::string &a, const std::string &b) {
                        return !a.empty() && (currentIndex + a.size() <= b.size()) && equals(a.begin(), a.end(), b.begin() + currentIndex, b.begin() + (currentIndex + a.size()), pred);
                    };

                    auto compareBack = [&](const std::string &a, const std::string &b) {
                        return !a.empty() && currentIndex + 1 >= a.size() && equals(a.begin(), a.end(), b.begin() + (currentIndex + 1 - a.size()), b.begin() + (currentIndex + 1), pred);
                    };

                    if (!isComment && !withinSingleLineComment && !withinSingleLineDocComment && !withinPreproc && !withinString) {
                        bool isLineComment = false;
                        bool isLineDocComment = false;
                        bool isBlockDocComment = false;
                        bool isBlockComment = false;
                        bool isGlobalDocComment = compareForth(m_languageDefinition.m_globalDocComment, line.m_chars);
                        if (!isGlobalDocComment) {
                            isBlockDocComment = compareForth(m_languageDefinition.m_blockDocComment, line.m_chars);
                            if (currentIndex < lineLength - m_languageDefinition.m_blockDocComment.length() && isBlockDocComment) {
                                currentIndex += m_languageDefinition.m_blockDocComment.length();
                                isBlockDocComment = !compareForth(m_languageDefinition.m_commentEnd, line.m_chars);
                                currentIndex -= m_languageDefinition.m_blockDocComment.length();
                            }
                            if (!isBlockDocComment) {
                                isBlockComment = compareForth(m_languageDefinition.m_commentStart, line.m_chars);
                                if (!isBlockComment) {
                                    isLineDocComment = compareForth(m_languageDefinition.m_docComment, line.m_chars);
                                    if (!isLineDocComment) {
                                        isLineComment = compareForth(m_languageDefinition.m_singleLineComment, line.m_chars);
                                    }
                                }
                            }
                        }

                        if (isLineComment) {
                            withinSingleLineComment = !isComment;
                            commentLength = m_languageDefinition.m_singleLineComment.size();
                        } else if (isLineDocComment) {
                            withinSingleLineDocComment = !isComment;
                            commentLength = m_languageDefinition.m_docComment.size();
                        } else {
                            if (isGlobalDocComment || isBlockDocComment || isBlockComment) {
                                commentStartLine = currentLine;
                                commentStartIndex = currentIndex;
                                commentStartProcessed = true;
                                if (currentIndex < lineLength - 4 && isBlockComment &&
                                    line.m_chars[currentIndex + 2] == m_languageDefinition.m_commentEnd[0] &&
                                    line.m_chars[currentIndex + 3] == m_languageDefinition.m_commentEnd[1]) {
                                    withinBlockComment = true;
                                    commentLength = m_languageDefinition.m_commentStart.size();
                                } else if (isGlobalDocComment) {
                                    withinGlobalDocComment = true;
                                    commentLength = m_languageDefinition.m_globalDocComment.size();
                                } else if (isBlockDocComment) {
                                    withinBlockDocComment = true;
                                    commentLength = m_languageDefinition.m_blockDocComment.size();
                                } else {
                                    withinBlockComment = true;
                                    commentLength = m_languageDefinition.m_commentStart.size();
                                }
                            }
                        }
                        isComment = (commentStartLine < currentLine || (commentStartLine == currentLine && commentStartIndex <= (i64) currentIndex));
                    }
                    if (!isspace(c))
                        setGlyphFlags();

                    if (compareBack(m_languageDefinition.m_commentEnd, line.m_chars) && ((commentStartLine != currentLine) || (commentStartIndex + commentLength < (i64) currentIndex))) {
                        withinBlockComment = false;
                        withinBlockDocComment = false;
                        withinGlobalDocComment = false;
                        commentStartProcessed = false;
                        closingComment = true;
                        commentStartLine = endLine;
                        commentStartIndex = 0;
                        commentLength = 0;
                    } else
                        closingComment = false;
                }


                if ((tempFlags.operator u8() == std::to_underlying(TabCommentDirectiveValues::BlockComment) || tempFlags.operator u8() == std::to_underlying(TabCommentDirectiveValues::BlockDocComment) ||
                     tempFlags.operator u8() == std::to_underlying(TabCommentDirectiveValues::GlobalDocComment)) && !commentStartProcessed && !closingComment) {
                    auto commentStart = findCommentEdge(lineIndexCoords(currentLine, currentIndex), -1).m_line;
                    if (commentStart >= 0 && commentStart < endLine) {
                        m_unfoldedLines[commentStart].m_colorized = false;
                        currentLine = commentStart - 1;
                        currentIndex = lineLength;
                        continue;
                    }
                }

                if ((s_delimiters.contains(c) || isDelimiter) && !withinString) {
                    bool included = isDelimiter;
                    if (!included && s_delimiterOperators.contains(c)) {
                        Coordinates current(currentLine, currentIndex);
                        if (m_codeBlocks.m_starts.contains(current) || m_codeBlocks.m_ends.contains(current)) {
                            included = true;
                        } else {
                            auto results = findLineDelimiterMatches(currentLine);
                            for (auto &result: results) {
                                if (result.m_start == (i32) currentIndex || result.m_end == (i32) currentIndex) {
                                    included = true;
                                    break;
                                }
                            }
                        }
                    } else
                        included = true;
                    if (included) {
                        Line::DelimiterValue delimiterFlag;
                        bool isStart = false;
                        bool isEnd = false;


                        if (s_openDelimiters.contains(c)) {
                            isStart = true;
                        } else if (s_closeDelimiters.contains(c)) {
                            isEnd = true;
                        } else if (isDelimiter) {
                            isStart = tempFlags.m_delimiterFlags.isStart();
                            isEnd = !isStart;
                        }

                        auto row = lineIndexToRow(currentLine);
                        if (isStart) {
                            // when folds are closed row numbers and line numbers are not the same.
                            delimiterFlag.setStart(true);
                            delimiterFlag.setOpen(row >= getGlobalRowMax() || rowToLineIndex(row + 1) <= currentLine + 1);
                            delimiterFlag.setActionable(!withinPreproc);
                        } else if (isEnd) {
                            delimiterFlag.setStart(false);
                            delimiterFlag.setOpen(row <= 0 || rowToLineIndex(row - 1) >= currentLine - 1);
                            delimiterFlag.setActionable(true);
                        } else {
                            delimiterFlag.setStart(isStart);
                            delimiterFlag.setOpen(tempFlags.m_delimiterFlags.isOpen());
                            delimiterFlag.setActionable(tempFlags.m_delimiterFlags.isActionable());
                        }

                        if (matchedDelimiter) {
                            Coordinates toCheck;
                            if (m_matchedDelimiter.m_nearIsStart == isStart)
                                toCheck = m_matchedDelimiter.m_nearCursor;
                            else
                                toCheck = m_matchedDelimiter.m_matched;
                            if (toCheck == Coordinates(currentLine, currentIndex))
                                delimiterFlag.setActive(true);
                            else
                                delimiterFlag.setActive(false);
                        } else
                            delimiterFlag.setActive(false);

                        Flags currentFlags(line.m_flags[currentIndex]);

                        if (delimiterFlag != currentFlags.m_delimiterFlags) {
                            Flags flags(delimiterFlag, currentFlags.m_tabCommentDirectiveFlags);
                            line.m_flags[currentIndex] = flags.operator u8();
                        }
                    }
                }
                auto utf8CharLen = utf8CharLength(c);
                if (utf8CharLen > 1) {
                    auto flags = line.m_flags[currentIndex];
                    for (i32 j = 1; j < utf8CharLen; j++) {
                        currentIndex++;
                        line.m_flags[currentIndex] = flags;
                    }
                }
                currentIndex++;
            }
            withinNotDef = !ifDefs.empty() ? !ifDefs.back() : false;

            if (tempFlags.m_tabCommentDirectiveFlags.m_value == TabCommentDirectiveValues::DirectiveDeactivated && !withinNotDef)
                m_unfoldedLines[currentLine].m_flags[currentIndex] = Flags(0).operator u8();

            if ((withinBlockComment || withinBlockDocComment || withinGlobalDocComment || withinNotDef) && currentLine < endLine - 1) {
                m_unfoldedLines[currentLine + 1].m_colorized = false;
            }
        }
        m_defines.clear();

        colorizeRange(force);
    }

    void Lines::setLanguageDefinition(const LanguageDefinition &languageDef) {
        m_languageDefinition = languageDef;
        m_regexList.clear();

        for (auto &r: m_languageDefinition.m_tokenRegexStrings)
            m_regexList.emplace_back(std::regex(r.first, std::regex_constants::optimize), r.second);
    }

    const Palette &TextEditor::getPalette() { return s_paletteBase; }

    void TextEditor::setPalette(const Palette &value) {
        s_paletteBase = value;
    }

    const Palette &TextEditor::getDarkPalette() {
        const static Palette p = {
                {
                        0xff7f7f7f, // Default
                        0xffd69c56, // Keyword
                        0xff00ff00, // Number
                        0xff7070e0, // String
                        0xff70a0e0, // Char literal
                        0xffffffff, // Punctuation
                        0xff408080, // Preprocessor
                        0xffaaaaaa, // Identifier
                        0xff9bc64d, // Known identifier
                        0xffc040a0, // Preproc identifier
                        0xff708020, // Global Doc Comment
                        0xff586820, // Doc Comment
                        0xff206020, // Comment (single line)
                        0xff406020, // Comment (multi line)
                        0xff004545, // Preprocessor deactivated
                        0xff101010, // Background
                        0xffe0e0e0, // Cursor
                        0x80a06020, // Selection
                        0x800020ff, // ErrorMarker
                        0x40f08000, // Breakpoint
                        0xff707000, // Line number
                        0x40000000, // Current line fill
                        0x40808080, // Current line fill (inactive)
                        0x40a0a0a0, // Current line edge
                }
        };
        return p;
    }

    const Palette &TextEditor::getLightPalette() {
        const static Palette p = {
                {
                        0xff7f7f7f, // None
                        0xffff0c06, // Keyword
                        0xff008000, // Number
                        0xff2020a0, // String
                        0xff304070, // Char literal
                        0xff000000, // Punctuation
                        0xff406060, // Preprocessor
                        0xff404040, // Identifier
                        0xff606010, // Known identifier
                        0xffc040a0, // Preproc identifier
                        0xff707820, // Global Doc Comment
                        0xff586020, // Doc Comment
                        0xff205020, // Comment (single line)
                        0xff405020, // Comment (multi line)
                        0xffa7cccc, // Preprocessor deactivated
                        0xffffffff, // Background
                        0xff000000, // Cursor
                        0x80600000, // Selection
                        0xa00010ff, // ErrorMarker
                        0x80f08000, // Breakpoint
                        0xff505000, // Line number
                        0x40000000, // Current line fill
                        0x40808080, // Current line fill (inactive)
                        0x40000000, // Current line edge
                }
        };
        return p;
    }

    const Palette &TextEditor::getRetroBluePalette() {
        const static Palette p = {
                {
                        0xff00ffff, // None
                        0xffffff00, // Keyword
                        0xff00ff00, // Number
                        0xff808000, // String
                        0xff808000, // Char literal
                        0xffffffff, // Punctuation
                        0xff008000, // Preprocessor
                        0xff00ffff, // Identifier
                        0xffffffff, // Known identifier
                        0xffff00ff, // Preproc identifier
                        0xff101010, // Global Doc Comment
                        0xff202020, // Doc Comment
                        0xff808080, // Comment (single line)
                        0xff404040, // Comment (multi line)
                        0xff004000, // Preprocessor deactivated
                        0xff800000, // Background
                        0xff0080ff, // Cursor
                        0x80ffff00, // Selection
                        0xa00000ff, // ErrorMarker
                        0x80ff8000, // Breakpoint
                        0xff808000, // Line number
                        0x40000000, // Current line fill
                        0x40808080, // Current line fill (inactive)
                        0x40000000, // Current line edge
                }
        };
        return p;
    }

    StringPair Lines::commentTokens(Line::TabCommentDirectiveValues flag) {
        switch (flag) {
            case Line::TabCommentDirectiveValues::LineComment:      return {m_languageDefinition.m_singleLineComment, ""                          };
            case Line::TabCommentDirectiveValues::LineDocComment:   return {m_languageDefinition.m_docComment, ""                           };
            case Line::TabCommentDirectiveValues::BlockComment:     return {m_languageDefinition.m_commentStart, m_languageDefinition.m_commentEnd};
            case Line::TabCommentDirectiveValues::BlockDocComment:  return {m_languageDefinition.m_blockDocComment, m_languageDefinition.m_commentEnd};
            case Line::TabCommentDirectiveValues::GlobalDocComment: return {m_languageDefinition.m_globalDocComment, m_languageDefinition.m_commentEnd};
            default:                                 return {"", ""};
        }
    }

    const ui::TextEditor::LanguageDefinition &LanguageDefinition::PatternLanguage() {
        static bool initialized = false;
        static ui::TextEditor::LanguageDefinition langDef;
        if (!initialized) {
            constexpr static std::array keywords = {
                    "using", "struct", "union", "enum", "bitfield", "be", "le", "if", "else", "match", "false", "true", "this", "parent", "addressof", "sizeof", "typenameof", "while", "for", "fn", "return", "break", "continue", "namespace", "in", "out", "ref", "null", "const", "unsigned", "signed", "try", "catch", "import", "as", "from"
            };
            for (auto &k : keywords)
                langDef.m_keywords.insert(k);

            constexpr static std::array builtInTypes = {
                    "u8", "u16", "u24", "u32", "u48", "u64", "u96", "u128", "s8", "s16", "s24", "s32", "s48", "s64", "s96", "s128", "float", "double", "char", "char16", "bool", "padding", "str", "auto"
            };
            for (const auto name : builtInTypes) {
                ui::TextEditor::Identifier id;
                id.m_declaration = "";
                langDef.m_identifiers.insert(std::make_pair(std::string(name), id));
            }
            constexpr static std::array directives = {
                    "include", "define", "ifdef", "ifndef", "endif", "undef", "pragma", "error"
            };
            for (const auto name : directives) {
                ui::TextEditor::Identifier id;
                id.m_declaration = "";
                langDef.m_preprocIdentifiers.insert(std::make_pair(std::string(name), id));
            }
            langDef.m_tokenize = [](std::string::const_iterator inBegin, std::string::const_iterator inEnd, std::string::const_iterator &outBegin, std::string::const_iterator &outEnd, ui::TextEditor::PaletteIndex &paletteIndex) -> bool {
                paletteIndex = ui::TextEditor::PaletteIndex::Max;

                while (inBegin < inEnd && isascii(*inBegin) && std::isblank(*inBegin))
                    ++inBegin;

                if (inBegin == inEnd) {
                    outBegin     = inEnd;
                    outEnd       = inEnd;
                    paletteIndex = ui::TextEditor::PaletteIndex::Default;
                } else if (ui::tokenizeCStyleIdentifier(inBegin, inEnd, outBegin, outEnd)) {
                    paletteIndex = ui::TextEditor::PaletteIndex::Identifier;
                } else if (ui::tokenizeCStyleNumber(inBegin, inEnd, outBegin, outEnd)) {
                    paletteIndex = ui::TextEditor::PaletteIndex::NumericLiteral;
                } else if (ui::tokenizeCStyleCharacterLiteral(inBegin, inEnd, outBegin, outEnd)) {
                    paletteIndex = ui::TextEditor::PaletteIndex::CharLiteral;
                } else if (ui::tokenizeCStyleString(inBegin, inEnd, outBegin, outEnd)) {
                    paletteIndex = ui::TextEditor::PaletteIndex::StringLiteral;
                } else if (ui::tokenizeCStyleSeparator(inBegin, inEnd, outBegin, outEnd)) {
                    paletteIndex = ui::TextEditor::PaletteIndex::Separator;
                } else if (ui::tokenizeCStyleOperator(inBegin, inEnd, outBegin, outEnd)) {
                    paletteIndex = ui::TextEditor::PaletteIndex::Operator;
                }
                return paletteIndex != ui::TextEditor::PaletteIndex::Max;
            };

            langDef.m_commentStart      = "/*";
            langDef.m_commentEnd        = "*/";
            langDef.m_singleLineComment = "//";
            langDef.m_globalDocComment  = "/*!";
            langDef.m_blockDocComment   = "/**";
            langDef.m_docComment        = "///";

            langDef.m_caseSensitive   = true;
            langDef.m_autoIndentation = true;
            langDef.m_preprocChar     = '#';

            langDef.m_name = "Pattern Language";

            initialized = true;
        }

        return langDef;
    }

    const ui::TextEditor::LanguageDefinition &LanguageDefinition::ConsoleLog() {
        static bool initialized = false;
        static ui::TextEditor::LanguageDefinition langDef;
        if (!initialized) {
            langDef.m_tokenize = [](std::string::const_iterator inBegin, std::string::const_iterator inEnd, std::string::const_iterator &outBegin, std::string::const_iterator &outEnd, ui::TextEditor::PaletteIndex &paletteIndex) -> bool {
                std::string_view inView(inBegin, inEnd);
                if (inView.starts_with("D:"))
                    paletteIndex = ui::TextEditor::PaletteIndex::DefaultText;
                else if (inView.starts_with("I:"))
                    paletteIndex = ui::TextEditor::PaletteIndex::DebugText;
                else if (inView.starts_with("W:"))
                    paletteIndex = ui::TextEditor::PaletteIndex::WarningText;
                else if (inView.starts_with("E:"))
                    paletteIndex = ui::TextEditor::PaletteIndex::ErrorText;
                else
                    paletteIndex = ui::TextEditor::PaletteIndex::Max;

                outBegin = inBegin;
                outEnd = inEnd;

                return true;
            };

            langDef.m_name = "Console Log";
            langDef.m_caseSensitive   = false;
            langDef.m_autoIndentation = false;

            initialized = true;
        }
        return langDef;
    }

    const LanguageDefinition &LanguageDefinition::CPlusPlus() {
        static bool inited = false;
        static LanguageDefinition langDef;
        if (!inited) {
            static const char *const cppKeywords[] = {
                    "alignas", "alignof", "and", "and_eq", "asm", "atomic_cancel", "atomic_commit", "atomic_noexcept",
                    "auto", "bitand", "bitor", "bool", "break", "case", "catch", "char", "char16_t", "char32_t",
                    "class", "compl", "concept", "const", "constexpr", "const_cast", "continue", "decltype", "default",
                    "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false",
                    "float", "for", "friend", "goto", "if", "import", "inline", "int", "long", "module", "mutable",
                    "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private",
                    "protected", "public", "register", "reinterpret_cast", "requires", "return", "short", "signed",
                    "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "synchronized", "template",
                    "this", "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union",
                    "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq"
            };
            for (auto &k: cppKeywords)
                langDef.m_keywords.insert(k);

            static const char *const identifiers[] = {
                    "abort", "abs", "acos", "asin", "atan", "atexit", "atof", "atoi", "atol", "ceil", "clock", "cosh",
                    "ctime", "div", "exit", "fabs", "floor", "fmod", "getchar", "getenv", "isalnum", "isalpha",
                    "isdigit", "isgraph", "ispunct", "isspace", "isupper", "kbhit", "log10", "log2", "log", "memcmp",
                    "modf", "pow", "printf", "sprintf", "snprintf", "putchar", "putenv", "puts", "rand", "remove",
                    "rename", "sinh", "sqrt", "srand", "strcat", "strcmp", "strerror", "time", "tolower", "toupper",
                    "std", "string", "vector", "map", "unordered_map", "set", "unordered_set", "min", "max"
            };
            for (auto &k: identifiers) {
                Identifier id;
                id.m_declaration = "Built-in function";
                langDef.m_identifiers.insert(std::make_pair(std::string(k), id));
            }

            langDef.m_tokenize = [](strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end, PaletteIndex &paletteIndex) -> bool {
                paletteIndex = PaletteIndex::Max;

                while (in_begin < in_end && isascii(*in_begin) && isblank(*in_begin))
                    in_begin++;

                if (in_begin == in_end) {
                    out_begin = in_end;
                    out_end = in_end;
                    paletteIndex = PaletteIndex::Default;
                } else if (tokenizeCStyleString(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::StringLiteral;
                else if (tokenizeCStyleCharacterLiteral(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::CharLiteral;
                else if (tokenizeCStyleIdentifier(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::Identifier;
                else if (tokenizeCStyleNumber(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::NumericLiteral;
                else if (tokenizeCStyleSeparator(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::Separator;
                else if (tokenizeCStyleOperator(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::Operator;

                return paletteIndex != PaletteIndex::Max;
            };

            langDef.m_commentStart = "/*";
            langDef.m_commentEnd = "*/";
            langDef.m_singleLineComment = "//";

            langDef.m_caseSensitive = true;
            langDef.m_autoIndentation = true;

            langDef.m_name = "C++";

            inited = true;
        }
        return langDef;
    }

    const LanguageDefinition &LanguageDefinition::HLSL() {
        static bool inited = false;
        static LanguageDefinition langDef;
        if (!inited) {
            static const char *const keywords[] = {
                    "AppendStructuredBuffer", "asm", "asm_fragment", "BlendState", "bool", "break", "Buffer",
                    "ByteAddressBuffer", "case", "cbuffer", "centroid", "class", "column_major", "compile",
                    "compile_fragment", "CompileShader", "const", "continue", "ComputeShader", "ConsumeStructuredBuffer",
                    "default", "DepthStencilState", "DepthStencilView", "discard", "do", "double", "DomainShader",
                    "dword", "else", "export", "extern", "false", "float", "for", "fxgroup", "GeometryShader",
                    "groupshared", "half", "Hullshader", "if", "in", "inline", "inout", "InputPatch", "int",
                    "interface", "line", "lineadj", "linear", "LineStream", "matrix", "min16float", "min10float",
                    "min16int", "min12int", "min16uint", "namespace", "nointerpolation", "noperspective", "NULL",
                    "out", "OutputPatch", "packoffset", "pass", "pixelfragment", "PixelShader", "point", "PointStream",
                    "precise", "RasterizerState", "RenderTargetView", "return", "register", "row_major", "RWBuffer",
                    "RWByteAddressBuffer", "RWStructuredBuffer", "RWTexture1D", "RWTexture1DArray", "RWTexture2D",
                    "RWTexture2DArray", "RWTexture3D", "sample", "sampler", "SamplerState", "SamplerComparisonState",
                    "shared", "snorm", "stateblock", "stateblock_state", "static", "string", "struct", "switch",
                    "StructuredBuffer", "tbuffer", "technique", "technique10", "technique11", "texture", "Texture1D",
                    "Texture1DArray", "Texture2D", "Texture2DArray", "Texture2DMS", "Texture2DMSArray", "Texture3D",
                    "TextureCube", "TextureCubeArray", "true", "typedef", "triangle", "triangleadj", "TriangleStream",
                    "uint", "uniform", "unorm", "unsigned", "vector", "vertexfragment", "VertexShader", "void",
                    "volatile", "while", "bool1", "bool2", "bool3", "bool4", "double1", "double2", "double3",
                    "double4", "float1", "float2", "float3", "float4", "int1", "int2", "int3", "int4", "in", "out",
                    "inout", "uint1", "uint2", "uint3", "uint4", "dword1", "dword2", "dword3", "dword4", "half1",
                    "half2", "half3", "half4", "float1x1", "float2x1", "float3x1", "float4x1", "float1x2", "float2x2",
                    "float3x2", "float4x2", "float1x3", "float2x3", "float3x3", "float4x3", "float1x4", "float2x4",
                    "float3x4", "float4x4", "half1x1", "half2x1", "half3x1", "half4x1", "half1x2", "half2x2", "half3x2",
                    "half4x2", "half1x3", "half2x3", "half3x3", "half4x3", "half1x4", "half2x4", "half3x4", "half4x4",
            };
            for (auto &k: keywords)
                langDef.m_keywords.insert(k);

            static const char *const identifiers[] = {
                    "abort", "abs", "acos", "all", "AllMemoryBarrier", "AllMemoryBarrierWithGroupSync", "any",
                    "asdouble", "asfloat", "asin", "asint", "asint", "asuint", "asuint", "atan", "atan2", "ceil",
                    "CheckAccessFullyMapped", "clamp", "clip", "cos", "cosh", "countbits", "cross", "D3DCOLORtoUBYTE4",
                    "ddx", "ddx_coarse", "ddx_fine", "ddy", "ddy_coarse", "ddy_fine", "degrees", "determinant",
                    "DeviceMemoryBarrier", "DeviceMemoryBarrierWithGroupSync", "distance", "dot", "dst", "errorf",
                    "EvaluateAttributeAtCentroid", "EvaluateAttributeAtSample", "EvaluateAttributeSnapped", "exp",
                    "exp2", "f16tof32", "f32tof16", "faceforward", "firstbithigh", "firstbitlow", "floor", "fma",
                    "fmod", "frac", "frexp", "fwidth", "GetRenderTargetSampleCount", "GetRenderTargetSamplePosition",
                    "GroupMemoryBarrier", "GroupMemoryBarrierWithGroupSync", "InterlockedAdd", "InterlockedAnd",
                    "InterlockedCompareExchange", "InterlockedCompareStore", "InterlockedExchange", "InterlockedMax",
                    "InterlockedMin", "InterlockedOr", "InterlockedXor", "isfinite", "isinf", "isnan", "ldexp",
                    "length", "lerp", "lit", "log", "log10", "log2", "mad", "max", "min", "modf", "msad4", "mul",
                    "noise", "normalize", "pow", "printf", "Process2DQuadTessFactorsAvg", "Process2DQuadTessFactorsMax",
                    "Process2DQuadTessFactorsMin", "ProcessIsolineTessFactors", "ProcessQuadTessFactorsAvg",
                    "ProcessQuadTessFactorsMax", "ProcessQuadTessFactorsMin", "ProcessTriTessFactorsAvg",
                    "ProcessTriTessFactorsMax", "ProcessTriTessFactorsMin", "radians", "rcp", "reflect", "refract",
                    "reversebits", "round", "rsqrt", "saturate", "sign", "sin", "sincos", "sinh", "smoothstep", "sqrt",
                    "step", "tan", "tanh", "tex1D", "tex1D", "tex1Dbias", "tex1Dgrad", "tex1Dlod", "tex1Dproj", "tex2D",
                    "tex2D", "tex2Dbias", "tex2Dgrad", "tex2Dlod", "tex2Dproj", "tex3D", "tex3D", "tex3Dbias",
                    "tex3Dgrad", "tex3Dlod", "tex3Dproj", "texCUBE", "texCUBE", "texCUBEbias", "texCUBEgrad",
                    "texCUBElod", "texCUBEproj", "transpose", "trunc"
            };
            for (auto &k: identifiers) {
                Identifier id;
                id.m_declaration = "Built-in function";
                langDef.m_identifiers.insert(std::make_pair(std::string(k), id));
            }

            langDef.m_tokenRegexStrings.emplace_back("[ \\t]*#[ \\t]*[a-zA-Z_]+", PaletteIndex::Directive);
            langDef.m_tokenRegexStrings.emplace_back(R"(L?\"(\\.|[^\"])*\")", PaletteIndex::StringLiteral);
            langDef.m_tokenRegexStrings.emplace_back(R"(\'\\?[^\']\')", PaletteIndex::CharLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][+-]?[0-9]+)?[fF]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?[0-9]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[0-7]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[xX][0-9a-fA-F]+[uU]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[a-zA-Z_][a-zA-Z0-9_]*", PaletteIndex::Identifier);
            langDef.m_tokenRegexStrings.emplace_back(R"([\!\%\^\&\*\-\+\=\~\|\<\>\?\/])", PaletteIndex::Operator);
            langDef.m_tokenRegexStrings.emplace_back(R"([\[\]\{\}\(\)\;\,\.])", PaletteIndex::Separator);
            langDef.m_commentStart = "/*";
            langDef.m_commentEnd = "*/";
            langDef.m_singleLineComment = "//";

            langDef.m_caseSensitive = true;
            langDef.m_autoIndentation = true;

            langDef.m_name = "HLSL";

            inited = true;
        }
        return langDef;
    }

    const LanguageDefinition &LanguageDefinition::GLSL() {
        static bool inited = false;
        static LanguageDefinition langDef;
        if (!inited) {
            static const char *const keywords[] = {
                    "auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum",
                    "extern", "float", "for", "goto", "if", "inline", "int", "long", "register", "restrict", "return",
                    "short", "signed", "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned", "void",
                    "volatile", "while", "_Alignas", "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic",
                    "_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local"
            };
            for (auto &k: keywords)
                langDef.m_keywords.insert(k);

            static const char *const identifiers[] = {
                    "abort", "abs", "acos", "asin", "atan", "atexit", "atof", "atoi", "atol", "ceil", "clock", "cosh",
                    "ctime", "div", "exit", "fabs", "floor", "fmod", "getchar", "getenv", "isalnum", "isalpha",
                    "isdigit", "isgraph", "ispunct", "isspace", "isupper", "kbhit", "log10", "log2", "log", "memcmp",
                    "modf", "pow", "putchar", "putenv", "puts", "rand", "remove", "rename", "sinh", "sqrt", "srand",
                    "strcat", "strcmp", "strerror", "time", "tolower", "toupper"
            };
            for (auto &k: identifiers) {
                Identifier id;
                id.m_declaration = "Built-in function";
                langDef.m_identifiers.insert(std::make_pair(std::string(k), id));
            }

            langDef.m_tokenRegexStrings.emplace_back("[ \\t]*#[ \\t]*[a-zA-Z_]+", PaletteIndex::Directive);
            langDef.m_tokenRegexStrings.emplace_back(R"(L?\"(\\.|[^\"])*\")", PaletteIndex::StringLiteral);
            langDef.m_tokenRegexStrings.emplace_back(R"(\'\\?[^\']\')", PaletteIndex::CharLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][+-]?[0-9]+)?[fF]?",PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?[0-9]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[0-7]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[xX][0-9a-fA-F]+[uU]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[a-zA-Z_][a-zA-Z0-9_]*", PaletteIndex::Identifier);
            langDef.m_tokenRegexStrings.emplace_back(R"([\!\%\^\&\*\-\+\=\~\|\<\>\?\/])", PaletteIndex::Operator);
            langDef.m_tokenRegexStrings.emplace_back(R"([\[\]\{\}\(\)\;\,\.])", PaletteIndex::Separator);
            langDef.m_commentStart = "/*";
            langDef.m_commentEnd = "*/";
            langDef.m_singleLineComment = "//";

            langDef.m_caseSensitive = true;
            langDef.m_autoIndentation = true;

            langDef.m_name = "GLSL";

            inited = true;
        }
        return langDef;
    }

    const LanguageDefinition &LanguageDefinition::C() {
        static bool inited = false;
        static LanguageDefinition langDef;
        if (!inited) {
            static const char *const keywords[] = {
                    "auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum",
                    "extern", "float", "for", "goto", "if", "inline", "int", "long", "register", "restrict", "return",
                    "short", "signed", "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned", "void",
                    "volatile", "while", "_Alignas", "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic",
                    "_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local"
            };
            for (auto &k: keywords)
                langDef.m_keywords.insert(k);

            static const char *const identifiers[] = {
                    "abort", "abs", "acos", "asin", "atan", "atexit", "atof", "atoi", "atol", "ceil", "clock", "cosh",
                    "ctime", "div", "exit", "fabs", "floor", "fmod", "getchar", "getenv", "isalnum", "isalpha",
                    "isdigit", "isgraph", "ispunct", "isspace", "isupper", "kbhit", "log10", "log2", "log", "memcmp",
                    "modf", "pow", "putchar", "putenv", "puts", "rand", "remove", "rename", "sinh", "sqrt", "srand",
                    "strcat", "strcmp", "strerror", "time", "tolower", "toupper"
            };
            for (auto &k: identifiers) {
                Identifier id;
                id.m_declaration = "Built-in function";
                langDef.m_identifiers.insert(std::make_pair(std::string(k), id));
            }

            langDef.m_tokenize = [](strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end, PaletteIndex &paletteIndex) -> bool {
                paletteIndex = PaletteIndex::Max;

                while (in_begin < in_end && isascii(*in_begin) && isblank(*in_begin))
                    in_begin++;

                if (in_begin == in_end) {
                    out_begin = in_end;
                    out_end = in_end;
                    paletteIndex = PaletteIndex::Default;
                } else if (tokenizeCStyleString(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::StringLiteral;
                else if (tokenizeCStyleCharacterLiteral(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::CharLiteral;
                else if (tokenizeCStyleIdentifier(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::Identifier;
                else if (tokenizeCStyleNumber(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::NumericLiteral;
                else if (tokenizeCStyleOperator(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::Operator;
                else if (tokenizeCStyleSeparator(in_begin, in_end, out_begin, out_end))
                    paletteIndex = PaletteIndex::Separator;

                return paletteIndex != PaletteIndex::Max;
            };

            langDef.m_commentStart = "/*";
            langDef.m_commentEnd = "*/";
            langDef.m_singleLineComment = "//";

            langDef.m_caseSensitive = true;
            langDef.m_autoIndentation = true;

            langDef.m_name = "C";

            inited = true;
        }
        return langDef;
    }

    const LanguageDefinition &LanguageDefinition::SQL() {
        static bool inited = false;
        static LanguageDefinition langDef;
        if (!inited) {
            static const char *const keywords[] = {
                    "ADD", "EXCEPT", "PERCENT", "ALL", "EXEC", "PLAN", "ALTER", "EXECUTE", "PRECISION", "AND", "EXISTS",
                    "PRIMARY", "ANY", "EXIT", "PRINT", "AS", "FETCH", "PROC", "ASC", "FILE", "PROCEDURE",
                    "AUTHORIZATION", "FILLFACTOR", "PUBLIC", "BACKUP", "FOR", "RAISERROR", "BEGIN", "FOREIGN", "READ",
                    "BETWEEN", "FREETEXT", "READTEXT", "BREAK", "FREETEXTTABLE", "RECONFIGURE", "BROWSE", "FROM",
                    "REFERENCES", "BULK", "FULL", "REPLICATION", "BY", "FUNCTION", "RESTORE", "CASCADE", "GOTO",
                    "RESTRICT", "CASE", "GRANT", "RETURN", "CHECK", "GROUP", "REVOKE", "CHECKPOINT", "HAVING", "RIGHT",
                    "CLOSE", "HOLDLOCK", "ROLLBACK", "CLUSTERED", "IDENTITY", "ROWCOUNT", "COALESCE", "IDENTITY_INSERT",
                    "ROWGUIDCOL", "COLLATE", "IDENTITYCOL", "RULE", "COLUMN", "IF", "SAVE", "COMMIT", "IN", "SCHEMA",
                    "COMPUTE", "INDEX", "SELECT", "CONSTRAINT", "INNER", "SESSION_USER", "CONTAINS", "INSERT", "SET",
                    "CONTAINSTABLE", "INTERSECT", "SETUSER", "CONTINUE", "INTO", "SHUTDOWN", "CONVERT", "IS", "SOME",
                    "CREATE", "JOIN", "STATISTICS", "CROSS", "KEY", "SYSTEM_USER", "CURRENT", "KILL", "TABLE",
                    "CURRENT_DATE", "LEFT", "TEXTSIZE", "CURRENT_TIME", "LIKE", "THEN", "CURRENT_TIMESTAMP", "LINENO",
                    "TO", "CURRENT_USER", "LOAD", "TOP", "CURSOR", "NATIONAL", "TRAN", "DATABASE", "NOCHECK",
                    "TRANSACTION", "DBCC", "NONCLUSTERED", "TRIGGER", "DEALLOCATE", "NOT", "TRUNCATE", "DECLARE",
                    "NULL", "TSEQUAL", "DEFAULT", "NULLIF", "UNION", "DELETE", "OF", "UNIQUE", "DENY", "OFF", "UPDATE",
                    "DESC", "OFFSETS", "UPDATETEXT", "DISK", "ON", "USE", "DISTINCT", "OPEN", "USER", "DISTRIBUTED",
                    "OPENDATASOURCE", "VALUES", "DOUBLE", "OPENQUERY", "VARYING", "DROP", "OPENROWSET", "VIEW", "DUMMY",
                    "OPENXML", "WAITFOR", "DUMP", "OPTION", "WHEN", "ELSE", "OR", "WHERE", "END", "ORDER", "WHILE",
                    "ERRLVL", "OUTER", "WITH", "ESCAPE", "OVER", "WRITETEXT"
            };

            for (auto &k: keywords)
                langDef.m_keywords.insert(k);

            static const char *const identifiers[] = {
                    "ABS", "ACOS", "ADD_MONTHS", "ASCII", "ASCIISTR", "ASIN", "ATAN", "ATAN2", "AVG", "BFILENAME",
                    "BIN_TO_NUM", "BITAND", "CARDINALITY", "CASE", "CAST", "CEIL", "CHARTOROWID", "CHR", "COALESCE",
                    "COMPOSE", "CONCAT", "CONVERT", "CORR", "COS", "COSH", "COUNT", "COVAR_POP", "COVAR_SAMP",
                    "CUME_DIST", "CURRENT_DATE", "CURRENT_TIMESTAMP", "DBTIMEZONE", "DECODE", "DECOMPOSE", "DENSE_RANK",
                    "DUMP", "EMPTY_BLOB", "EMPTY_CLOB", "EXP", "EXTRACT", "FIRST_VALUE", "FLOOR", "FROM_TZ", "GREATEST",
                    "GROUP_ID", "HEXTORAW", "INITCAP", "INSTR", "INSTR2", "INSTR4", "INSTRB", "INSTRC", "LAG",
                    "LAST_DAY", "LAST_VALUE", "LEAD", "LEAST", "LENGTH", "LENGTH2", "LENGTH4", "LENGTHB", "LENGTHC",
                    "LISTAGG", "LN", "LNNVL", "LOCALTIMESTAMP", "LOG", "LOWER", "LPAD", "LTRIM", "MAX", "MEDIAN", "MIN",
                    "MOD", "MONTHS_BETWEEN", "NANVL", "NCHR", "NEW_TIME", "NEXT_DAY", "NTH_VALUE", "NULLIF",
                    "NUMTODSINTERVAL", "NUMTOYMINTERVAL", "NVL", "NVL2", "POWER", "RANK", "RAWTOHEX", "REGEXP_COUNT",
                    "REGEXP_INSTR", "REGEXP_REPLACE", "REGEXP_SUBSTR", "REMAINDER", "REPLACE", "ROUND", "ROWNUM",
                    "RPAD", "RTRIM", "SESSIONTIMEZONE", "SIGN", "SIN", "SINH", "SOUNDEX", "SQRT", "STDDEV", "SUBSTR",
                    "SUM", "SYS_CONTEXT", "SYSDATE", "SYSTIMESTAMP", "TAN", "TANH", "TO_CHAR", "TO_CLOB", "TO_DATE",
                    "TO_DSINTERVAL", "TO_LOB", "TO_MULTI_BYTE", "TO_NCLOB", "TO_NUMBER", "TO_SINGLE_BYTE",
                    "TO_TIMESTAMP", "TO_TIMESTAMP_TZ", "TO_YMINTERVAL", "TRANSLATE", "TRIM", "TRUNC", "TZ_OFFSET",
                    "UID", "UPPER", "USER", "USERENV", "VAR_POP", "VAR_SAMP", "VARIANCE", "VSIZE "
            };
            for (auto &k: identifiers) {
                Identifier id;
                id.m_declaration = "Built-in function";
                langDef.m_identifiers.insert(std::make_pair(std::string(k), id));
            }

            langDef.m_tokenRegexStrings.emplace_back("[ \\t]*#[ \\t]*[a-zA-Z_]+", PaletteIndex::Directive);
            langDef.m_tokenRegexStrings.emplace_back(R"(L?\"(\\.|[^\"])*\")", PaletteIndex::StringLiteral);
            langDef.m_tokenRegexStrings.emplace_back(R"(\'\\?[^\']\')", PaletteIndex::CharLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][+-]?[0-9]+)?[fF]?",PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?[0-9]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[0-7]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[xX][0-9a-fA-F]+[uU]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[a-zA-Z_][a-zA-Z0-9_]*", PaletteIndex::Identifier);
            langDef.m_tokenRegexStrings.emplace_back(R"([\!\%\^\&\*\-\+\=\~\|\<\>\?\/])", PaletteIndex::Operator);
            langDef.m_tokenRegexStrings.emplace_back(R"([\[\]\{\}\(\)\;\,\.])", PaletteIndex::Separator);

            langDef.m_commentStart = "/*";
            langDef.m_commentEnd = "*/";
            langDef.m_singleLineComment = "//";

            langDef.m_caseSensitive = false;
            langDef.m_autoIndentation = false;

            langDef.m_name = "SQL";

            inited = true;
        }
        return langDef;
    }

    const LanguageDefinition &LanguageDefinition::AngelScript() {
        static bool inited = false;
        static LanguageDefinition langDef;
        if (!inited) {
            static const char *const keywords[] = {
                    "and", "abstract", "auto", "bool", "break", "case", "cast", "class", "const", "continue", "default",
                    "do", "double", "else", "enum", "false", "final", "float", "for", "from", "funcdef", "function",
                    "get", "if", "import", "in", "inout", "int", "interface", "int8", "int16", "int32", "int64", "is",
                    "mixin", "namespace", "not", "null", "or", "out", "override", "private", "protected", "return",
                    "set", "shared", "super", "switch", "this ", "true", "typedef", "uint", "uint8", "uint16", "uint32",
                    "uint64", "void", "while", "xor"
            };

            for (auto &k: keywords)
                langDef.m_keywords.insert(k);

            static const char *const identifiers[] = {
                    "cos", "sin", "tab", "acos", "asin", "atan", "atan2", "cosh", "sinh", "tanh", "log", "log10", "pow",
                    "sqrt", "abs", "ceil", "floor", "fraction", "closeTo", "fpFromIEEE", "fpToIEEE", "complex",
                    "opEquals", "opAddAssign", "opSubAssign", "opMulAssign", "opDivAssign", "opAdd", "opSub", "opMul",
                    "opDiv"
            };
            for (auto &k: identifiers) {
                Identifier id;
                id.m_declaration = "Built-in function";
                langDef.m_identifiers.insert(std::make_pair(std::string(k), id));
            }

            langDef.m_tokenRegexStrings.emplace_back("[ \\t]*#[ \\t]*[a-zA-Z_]+", PaletteIndex::Directive);
            langDef.m_tokenRegexStrings.emplace_back(R"(L?\"(\\.|[^\"])*\")", PaletteIndex::StringLiteral);
            langDef.m_tokenRegexStrings.emplace_back(R"(\'\\?[^\']\')", PaletteIndex::CharLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][+-]?[0-9]+)?[fF]?",PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?[0-9]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[0-7]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[xX][0-9a-fA-F]+[uU]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[a-zA-Z_][a-zA-Z0-9_]*", PaletteIndex::Identifier);
            langDef.m_tokenRegexStrings.emplace_back(R"([\!\%\^\&\*\-\+\=\~\|\<\>\?\/])", PaletteIndex::Operator);
            langDef.m_tokenRegexStrings.emplace_back(R"([\[\]\{\}\(\)\;\,\.])", PaletteIndex::Separator);

            langDef.m_commentStart = "/*";
            langDef.m_commentEnd = "*/";
            langDef.m_singleLineComment = "//";

            langDef.m_caseSensitive = true;
            langDef.m_autoIndentation = true;

            langDef.m_name = "AngelScript";

            inited = true;
        }
        return langDef;
    }

    const LanguageDefinition &LanguageDefinition::Lua() {
        static bool inited = false;
        static LanguageDefinition langDef;
        if (!inited) {
            static const char *const keywords[] = {
                    "and", "break", "do", "", "else", "elseif", "end", "false", "for", "function", "if", "in", "",
                    "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"
            };

            for (auto &k: keywords)
                langDef.m_keywords.insert(k);

            static const char *const identifiers[] = {
                    "assert", "collectgarbage", "dofile", "error", "getmetatable", "ipairs", "loadfile", "load",
                    "loadstring", "next", "pairs", "pcall", "print", "rawequal", "rawlen", "rawget", "rawset", "select",
                    "setmetatable", "tonumber", "tostring", "type", "xpcall", "_G", "_VERSION", "arshift", "band",
                    "bnot", "bor", "bxor", "btest", "extract", "lrotate", "lshift", "replace", "rrotate", "rshift",
                    "create", "resume", "running", "status", "wrap", "yield", "isyieldable", "debug", "getuservalue",
                    "gethook", "getinfo", "getlocal", "getregistry", "getmetatable", "getupvalue", "upvaluejoin",
                    "upvalueid", "setuservalue", "sethook", "setlocal", "setmetatable", "setupvalue", "traceback",
                    "close", "flush", "input", "lines", "open", "output", "popen", "read", "tmpfile", "type", "write",
                    "close", "flush", "lines", "read", "seek", "setvbuf", "write", "__gc", "__tostring", "abs", "acos",
                    "asin", "atan", "ceil", "cos", "deg", "exp", "tointeger", "floor", "fmod", "ult", "log", "max",
                    "min", "modf", "rad", "random", "randomseed", "sin", "sqrt", "string", "tan", "type", "atan2",
                    "cosh", "sinh", "tanh", "pow", "frexp", "ldexp", "log10", "pi", "huge", "maxinteger", "mininteger",
                    "loadlib", "searchpath", "seeall", "preload", "cpath", "path", "searchers", "loaded", "module",
                    "require", "clock", "date", "difftime", "execute", "exit", "getenv", "remove", "rename",
                    "setlocale", "time", "tmpname", "byte", "char", "dump", "find", "format", "gmatch", "gsub", "len",
                    "lower", "match", "rep", "reverse", "sub", "upper", "pack", "packsize", "unpack", "concat", "maxn",
                    "insert", "pack", "unpack", "remove", "move", "sort", "offset", "codepoint", "char", "len", "codes",
                    "charpattern", "coroutine", "table", "io", "os", "string", "utf8", "bit32", "math", "debug",
                    "package"
            };
            for (auto &k: identifiers) {
                Identifier id;
                id.m_declaration = "Built-in function";
                langDef.m_identifiers.insert(std::make_pair(std::string(k), id));
            }

            langDef.m_tokenRegexStrings.emplace_back(R"([ \t]*#[ \t]*[a-zA-Z_]+)", PaletteIndex::Directive);
            langDef.m_tokenRegexStrings.emplace_back(R"(L?\"(\\.|[^\"])*\")", PaletteIndex::StringLiteral);
            langDef.m_tokenRegexStrings.emplace_back(R"(\'\\?[^\']\')", PaletteIndex::CharLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?([0-9]+([.][0-9]*)?|[.][0-9]+)([eE][+-]?[0-9]+)?[fF]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[+-]?[0-9]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[0-7]+[Uu]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("0[xX][0-9a-fA-F]+[uU]?[lL]?[lL]?", PaletteIndex::NumericLiteral);
            langDef.m_tokenRegexStrings.emplace_back("[a-zA-Z_][a-zA-Z0-9_]*", PaletteIndex::Identifier);
            langDef.m_tokenRegexStrings.emplace_back(R"([\!\%\^\&\*\-\+\=\~\|\<\>\?\/])", PaletteIndex::Operator);
            langDef.m_tokenRegexStrings.emplace_back(R"([\[\]\{\}\(\)\;\,\.])", PaletteIndex::Separator);

            langDef.m_commentStart = "--[[";
            langDef.m_commentEnd = "]]";
            langDef.m_singleLineComment = "--";

            langDef.m_caseSensitive = true;
            langDef.m_autoIndentation = false;

            langDef.m_name = "Lua";

            inited = true;
        }
        return langDef;
    }

    bool tokenizeCStyleString(strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end) {
        auto p = in_begin;

        if (*p == '"') {
            p++;

            while (p < in_end) {
                // handle end of string
                if (*p == '"') {
                    out_begin = in_begin;
                    out_end = p + 1;
                    return true;
                }

                // handle escape character for "
                if (*p == '\\' && p + 1 < in_end) {
                    if (p[1] == '\\' || p[1] == '"') {
                        p++;
                    }
                }

                p++;
            }
        }

        return false;
    }

    bool tokenizeCStyleCharacterLiteral(strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end) {
        auto p = in_begin;

        if (*p == '\'') {
            p++;

            // handle escape characters
            if (p < in_end && *p == '\\')
                p++;

            if (p < in_end)
                p++;

            // handle end of character literal
            if (p < in_end && *p == '\'') {
                out_begin = in_begin;
                out_end = p + 1;
                return true;
            }
        }

        return false;
    }

    bool tokenizeCStyleIdentifier(strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end) {
        auto p = in_begin;

        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '_' || *p == '$') {
            p++;

            while ((p < in_end) && ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_'))
                p++;

            out_begin = in_begin;
            out_end = p;
            return true;
        }

        return false;
    }

    bool tokenizeCStyleNumber(strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end) {
        auto p = in_begin;

        const bool startsWithNumber = *p >= '0' && *p <= '9';

        if (!startsWithNumber)
            return false;

        p++;

        bool hasNumber = startsWithNumber;

        while (p < in_end && (*p >= '0' && *p <= '9')) {
            hasNumber = true;

            p++;
        }

        if (!hasNumber)
            return false;

        bool isFloat = false;
        bool isHex = false;
        bool isBinary = false;

        if (p < in_end) {
            if (*p == '.') {
                isFloat = true;

                p++;

                while (p < in_end && (*p >= '0' && *p <= '9'))
                    p++;
            } else if (*p == 'x' || *p == 'X') {
                // hex formatted integer of the type 0xef80

                isHex = true;

                p++;

                while (p < in_end && ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F') || *p == '.' || *p == 'p' || *p == 'P'))
                    p++;
            } else if (*p == 'b' || *p == 'B') {
                // binary formatted integer of the type 0b01011101

                isBinary = true;

                p++;

                while (p < in_end && (*p >= '0' && *p <= '1'))
                    p++;
            }
        }

        if (!isHex && !isBinary) {
            // floating point exponent
            if (p < in_end && (*p == 'e' || *p == 'E')) {
                isFloat = true;

                p++;

                if (p < in_end && (*p == '+' || *p == '-'))
                    p++;

                bool hasDigits = false;

                while (p < in_end && (*p >= '0' && *p <= '9')) {
                    hasDigits = true;

                    p++;
                }

                if (!hasDigits)
                    return false;
            }

            // single and double precision floating point type
            if (p < in_end && (*p == 'f' || *p == 'F' || *p == 'd' || *p == 'D'))
                p++;
        }

        if (!isFloat) {
            // integer size type
            while (p < in_end && (*p == 'u' || *p == 'U' || *p == 'l' || *p == 'L'))
                p++;
        }

        out_begin = in_begin;
        out_end = p;
        return true;
    }

    bool tokenizeCStyleOperator(strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end) {
        (void) in_end;

        switch (*in_begin) {
            case '!':
            case '%':
            case '^':
            case '&':
            case '*':
            case '-':
            case '+':
            case '=':
            case '~':
            case '|':
            case '<':
            case '>':
            case '?':
            case ':':
            case '/':
            case '@':
                out_begin = in_begin;
                out_end = in_begin + 1;
                return true;
            default:
                return false;
        }
    }

    bool tokenizeCStyleSeparator(strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end) {
        (void) in_end;

        switch (*in_begin) {
            case '[':
            case ']':
            case '{':
            case '}':
            case '(':
            case ')':
            case ';':
            case ',':
            case '.':
                out_begin = in_begin;
                out_end = in_begin + 1;
                return true;
            default:
                return false;
        }
    }
}
