#pragma once

#include <string>
#include <utility>
#include <vector>
#include <array>
#include <memory>
#include <functional>
#include <unordered_set>
#include <unordered_map>
#include <map>
#include <atomic>
#include <regex>
#include <chrono>
#include <iostream>
#include <set>
#include "imgui.h"
#include "imgui_internal.h"
#include <hex/helpers/utils.hpp>
#include <hex/helpers/types.hpp>
#include <pl/core/token.hpp>
#include <pl/core/tokens.hpp>
#include <pl/helpers/safe_iterator.hpp>
#include <pl/core/location.hpp>

namespace hex::ui {
    using strConstIter = std::string::const_iterator;

    // the valid range for indices is [-M, M-1] M > 0
    // -M is 0 and -1 os M - 1
    inline i32 mod(i32 a, i32 M) {
        a = std::clamp(a, -M, M - 1);
        return a < 0 ? a + M : a;
    }

    class TextEditor {
    public:
        class Lines;
        class Line;
        class Range;

        // Allows you to select which ends if any to include
        // When checking if intervals contain other intervals
        // Ends can be extended by one.
        enum class Include : u8 {
            // Don't include and don't extend either end
            None = 0,
            // Include the unextended end but not the start
            End = 0b0001,
            // Include the extended end but not the start
            ExtendEnd = 0b0010,
            // Mask for end inclusion
            EndMask = 0b0011,
            // Include the unextended start but not the end
            Start = 0b0100,
            // include unextended start, include unextended end
            Both = 0b0101,
            //include extended end, Include unextended start,
            ExtendEndStart = 0b0110,
            // Include extended start but not the end
            ExtendStart = 0b1000,
            // Include extended start, include unextended end
            ExtendStartEnd = 0b1001,
            // include both extended ends
            ExtendBoth = 0b1010,
            // Mask for start inclusion
            StartMask = 0b1100,
        };
        using Location          = pl::core::Location;

        class Interval {
        public:
            friend class TextEditor;
            friend class Range;
            Interval() : m_start(0), m_end(0) {}
            Interval(i32 start, i32 end) : m_start(start), m_end(end) {
                if (m_start > m_end) std::swap(m_start, m_end);}
            Interval(const Interval &other) = default;
            explicit Interval(ImVec2 vec) : m_start((i32)vec.x), m_end((i32)vec.y) {
                if (m_start > m_end) std::swap(m_start, m_end);}

            Interval &operator=(const Interval &interval);
            Interval &operator=(Interval &&interval) noexcept;
            bool operator<(const Interval &other) const { return other.m_end == m_end ? other.m_start < m_start :  m_end < other.m_end; }
            bool operator>(const Interval &other) const { return other.m_end == m_end ? other.m_start > m_start :  m_end > other.m_end; }
            bool operator==(const Interval &other) const { return m_start == other.m_start && m_end == other.m_end; }
            bool operator!=(const Interval &other) const { return m_start != other.m_start || m_end != other.m_end; }
            bool operator<=(const Interval &other) const { return other.m_end == m_end ? other.m_start  <= m_start : m_end < other.m_end; }
            bool operator>=(const Interval &other) const { return other.m_end == m_end ? other.m_start  >= m_start : m_end > other.m_end; }
            [[nodiscard]] bool contains_or_equals(const Interval &other) const { return other.m_start >= m_start && other.m_end <= m_end; }
            [[nodiscard]] bool contains(const Interval &other) const { return (other.m_start >= m_start && other.m_end < m_end) || (other.m_start > m_start && other.m_end <= m_end); }
            [[nodiscard]] bool contains(i32 value, Include endsInclusive = Include::Both) const;
            [[nodiscard]] bool contiguous(const Interval &other) const;
            explicit operator ImVec2() const { return {(float)m_start, (float)m_end}; }
        private:
            i32 m_start;
            i32 m_end;
        };

        class Range {
        public:
            friend class TextEditor;
            friend class Lines;
            friend class Line;

            // Coordinates represent 2-dimensional points used to identify locations in the pattern editor.
            // as line number and column number pairs. Coordinates can be folded and unfolded. Folded
            // lines are called rows. Columns keep their name. You can convert lines to rows and vice versa or
            // the supplied functions to convert whole coordinates. Unfolded and folded coordinates come in two types.
            // The first one referred to as (plain) coordinates correspond to the line number for the y component
            // and the utf8 character index within the line for the x coordinate. The  second kind are given the
            // name of Index coordinate or just plain index. These correspond directly
            // to the indices of the c++ containers holding the editor data. Negative values are used to index
            // from the end of the respective c++ container. In any document with N lines and M_N columns on each line
            // first character can be described equally by the Coordinates (0,0) or (-M, -N_0) and the last one as either
            // (M-1, N_(M-1)-1) or  just (-1,-1).
            class Coordinates {
            public:
                friend class TextEditor;
                friend class ViewPatternEditor;
                Coordinates() : m_line(0), m_column(0) {}
                explicit Coordinates(Location location) : m_line(location.line - 1), m_column(location.column - 1) {}
                Coordinates(i32 lineIndex, i32 column) : m_line(lineIndex), m_column(column) {}
                explicit Coordinates(const Interval &interval) : m_line(interval.m_start), m_column(interval.m_end) {}
                Coordinates sanitize(Lines &lines);
                i32 maxColumn(Line &line) const { return line.maxColumn(); };
                [[nodiscard]] bool operator==(const Coordinates &o) const;
                [[nodiscard]] bool operator!=(const Coordinates &o) const;
                [[nodiscard]] bool operator<(const Coordinates &o) const;
                [[nodiscard]] bool operator>(const Coordinates &o) const;
                [[nodiscard]] bool operator<=(const Coordinates &o) const;
                [[nodiscard]] bool operator>=(const Coordinates &o) const;
                [[nodiscard]] Coordinates operator+(const Coordinates &o) const;
                [[nodiscard]] Coordinates operator-(const Coordinates &o) const;
                [[nodiscard]] Coordinates operator+(const std::string &o) const;
                [[nodiscard]] Coordinates operator-(const std::string &o) const;
                [[nodiscard]] i32 getLine() const { return m_line; }
                [[nodiscard]] i32 getColumn() const { return m_column; }
                [[nodiscard]] Location toLocation(const pl::api::Source* source) const { return Location(source, m_line + 1, m_column + 1, 1); }

            private:
                i32 m_line, m_column;
            };

            Range() = default;
            explicit Range(std::pair<Coordinates,Coordinates> coords) : m_start(coords.first), m_end(coords.second) {
                if (m_start > m_end) { std::swap(m_start, m_end); }}
            explicit Range(Coordinates start) : m_start(start), m_end(InvalidEndCoordinates) {}
            Range(Coordinates start, Coordinates end) : m_start(start), m_end(end) {
                if (m_start > m_end) { std::swap(m_start, m_end); }}
            explicit Range(const Interval &lines) : m_start(Coordinates(lines.m_start, 0)), m_end(Coordinates(lines.m_end, 0)) {
                if (m_start > m_end) { std::swap(m_start, m_end); }}


            [[nodiscard]] Interval getSelectedLines() const;
            [[nodiscard]] Interval getSelectedColumns(Lines *lines) const;
            Coordinates getStart() { return m_start; }
            Coordinates getEnd() { return m_end; }
            [[nodiscard]] bool isSingleLine() const;
            [[nodiscard]] bool contains(const Coordinates &coordinates, Include endsInclusive = Include::End) const;
            [[nodiscard]] bool contains(const Range &range, Include endsInclusive = Include::End) const;
            [[nodiscard]] bool containsLine(i32 value, Include endsInclusive = Include::End) const;
            [[nodiscard]] bool containsColumn(Lines *lines, i32 value, Include endsInclusive = Include::End) const;
            [[nodiscard]] bool overlaps(const Range &o, Include endsInclusive = Include::End) const;
            [[nodiscard]] bool interleaves(const Range &o, Include endsInclusive = Include::End) const;
            [[nodiscard]] bool operator==(const Range &o) const;
            [[nodiscard]] bool operator!=(const Range &o) const;
            [[nodiscard]] bool operator<(const Range &o) const;
            [[nodiscard]] bool operator>(const Range &o) const;
            [[nodiscard]] bool operator<=(const Range &o) const;
            [[nodiscard]] bool operator>=(const Range &o) const;
            [[nodiscard]] Range operator+(const Range &o) const;
            [[nodiscard]] Range operator-(const Range &o) const;

        private:
            Coordinates m_start;
            Coordinates m_end;
        };

        using Coordinates = Range::Coordinates;

        class EditorState {
        public:
            friend class TextEditor;
            [[nodiscard]] bool operator==(const EditorState &o) const;
            EditorState() = default;
            EditorState(Range selection, Coordinates cursorPosition) : m_selection(selection), m_cursorPosition(cursorPosition) {}
        private:
            Range m_selection;
            Coordinates m_cursorPosition;
        };

        class UndoRecord;

        using UndoRecords   = std::vector<UndoRecord>;

        struct Match {
            bool excluded;
            i64 byteIndex;
            i64 length;
            bool operator==(const Match &o) const {
                return byteIndex == o.byteIndex && length == o.length;
            }
        };
        using Matches    = std::vector<Match>;
        struct ExcludedMatch {
            ExcludedMatch(Match match, i32 index) : index(index), byteIndex(match.byteIndex), length(match.length) {}

            bool operator==(const ExcludedMatch &o) const {
                return byteIndex == o.byteIndex && length == o.length;
            }

            i32 index;
            i64 byteIndex;
            i64 length;
        };
        using ExcludedMatches = std::vector<ExcludedMatch>;

        struct MatchesContainer {
            Matches m_entries;
            [[nodiscard]] i32 size() const { return m_entries.size(); }
            void reserve(size_t newSize) { m_entries.reserve(newSize); }
            void push_back(const Match &match) { m_entries.push_back(match); }
            Match back() { return m_entries.back(); }
            void clear() { m_entries.clear(); }
            bool empty() { return m_entries.empty(); }
            Match &operator[](i32 index) {
                return m_entries[index];
            }
        };

        struct ExcludedMatchesContainer {
            ExcludedMatches m_entries;
            bool m_enableDraw{};
            void push_back(const ExcludedMatch &match) { m_entries.push_back(match); }
            [[nodiscard]] i32 size() const { return (i32)m_entries.size(); }
            void clear() { m_entries.clear(); }
            void setEnableDraw(bool enable);
            void draw(Lines *lines, ImVec2 contentSize);
        };

        class FindReplaceHandler {
        public:
            enum class ErrorCode : i8 { NothingToSearch = -3, EmptyFindWord = -2,  InvalidRegEx = -1, NoMatches = 0, NoError = 1};
            FindReplaceHandler() : m_undoRecords({}), m_matches({}) {}
            Matches &getMatches() { return m_matches.m_entries; }
            ExcludedMatches &getExcludedEntries() { return m_excludedMatches.m_entries; }
            ExcludedMatchesContainer &getExcludedMatches() { return m_excludedMatches; }
            i32 findMatch(bool toReplace = false);
            i32 replaceNext();
            i32 replace();
            i32 replaceAll();
            void exclude();
            void include();
            void setLines(Lines *lines) { m_lines = lines; }
            std::string &getFindWord() { return m_findWord; }
            bool setFindWord(const std::string &findWord);
            std::string &getReplaceWord() { return m_replaceWord; }
            bool setReplaceWord(const std::string &replaceWord);
            void selectFound(i32 found, bool toRender = true);
            ErrorCode findAllMatches();
            //i32 findPosition(Coordinates pos);
            [[nodiscard]] bool getMatchCase() const { return m_matchCase; }
            bool setMatchCase(bool matchCase);
            [[nodiscard]] bool getWholeWord() const { return m_wholeWord; }
            bool setWholeWord(bool wholeWord);
            [[nodiscard]] bool getFindRegEx() const { return m_findRegEx; }
            bool setFindRegEx(bool findRegEx);
            void markDirty() { m_dirty = true; m_currentIndex = m_matches.size(); }
            void setForward(bool forward) { m_forward = forward; }
            bool getForward() { return m_forward; }
            void restoreExcludedMatches();
            void resetExcludedMatches();
            void setEnableDraw(bool enable);
            void drawCurrent(ImVec2 contentSize);

            UndoRecords m_undoRecords;
        private:
            ErrorCode search(const std::string &needle, const std::string &haystack);
            Lines *m_lines{nullptr};
            std::string m_findWord;
            std::string m_replaceWord;
            bool m_matchCase{false};
            bool m_wholeWord{false};
            bool m_findRegEx{false};
            MatchesContainer m_matches;
            ExcludedMatchesContainer m_excludedMatches;
            i32 m_currentIndex{1};
            bool m_forward{true};
            bool m_dirty{true};
            ErrorCode m_lastError{ErrorCode::NoError};
            bool m_enableDraw{false};
        };

        enum class PaletteIndex : u8 {
            Default, Identifier, Directive, Operator, Separator, BuiltInType, Keyword, NumericLiteral, StringLiteral, CharLiteral, Cursor, Background, LineNumber, Selection, Breakpoint, ErrorMarker, PreprocessorDeactivated,
            CurrentLineFill, CurrentLineFillInactive, CurrentLineEdge, ErrorText, WarningText, DebugText, DefaultText, Attribute, PatternVariable, LocalVariable, CalculatedPointer, TemplateArgument, Function, View,
            FunctionVariable, FunctionParameter, UserDefinedType, PlacedVariable, GlobalVariable, NameSpace, TypeDef, UnkIdentifier, DocComment, DocBlockComment, BlockComment, GlobalDocComment, Comment, PreprocIdentifier, Max
        };


        class ActionableBox {
        public:
            ActionableBox() : m_box(ImRect(ImVec2(0, 0), ImVec2(0, 0))), m_maxY(0) {};
            ActionableBox(const ImRect &box, float maxY) : m_box(box), m_maxY(maxY) {}

            [[nodiscard]] ImRect &getBox() const { return const_cast<ImRect &>(m_box);}
            void setBox(const ImRect &box) { m_box = box; }

            virtual bool trigger();
            virtual void callback() {}
            virtual ~ActionableBox() = default;
            void shiftBoxVertically(float lineCount, float lineHeight);
        private:
            ImRect m_box;
            float m_maxY;
        };

        class CursorChangeBox : public ActionableBox {
        public:
            CursorChangeBox() : ActionableBox(ImRect(ImVec2(0, 0), ImVec2(0, 0)), 0) {}
            CursorChangeBox(const ImRect &box, float maxY) : ActionableBox(box, maxY) {}

            void callback() override { ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);}
        };

        class ErrorGotoBox : public ActionableBox {
        public:
            ErrorGotoBox() = default;
            ErrorGotoBox(const ImRect &box, float maxY, const Coordinates &pos, TextEditor *editor) : ActionableBox(box, maxY), m_pos(pos), m_editor(editor) {}

            bool trigger() override { return ActionableBox::trigger() && ImGui::IsMouseClicked(0);}
            void callback() override { m_editor->jumpToCoords(m_pos);}
        private:
            Coordinates m_pos;
            TextEditor *m_editor = nullptr;
        };

        class ErrorHoverBox : public ActionableBox {
        public:
            ErrorHoverBox() = default;
            ErrorHoverBox(const ImRect &box, float maxY, const Coordinates &pos, const char *errorText) : ActionableBox(box, maxY), m_pos(pos), m_errorText(errorText) {}

            void callback() override;
        private:
            Coordinates m_pos;
            std::string m_errorText;
        };


        class CodeFold : public ActionableBox {
        public:
            CodeFold() = default;
            explicit CodeFold(Lines *lines, Range block, const ImRect &startBox, const ImRect &endBox, float maxY);

            bool trigger() override;
            void callback() override;
            bool startHovered();
            bool endHovered();
            bool isDetected();
            [[nodiscard]] bool isOpen() const;
            void open();
            void close();
            void moveFoldStart(float lineCount, float lineHeight);
            void moveFoldEnd(float lineCount, float lineHeight);
        private:
            Lines *m_lines = nullptr;
            Range m_block;
            CursorChangeBox m_codeFoldStartCursorBox;
            ActionableBox m_codeFoldEndActionBox;
            CursorChangeBox m_codeFoldEndCursorBox;
        };

        class CodeFoldTooltip : public ActionableBox {
        public:
            CodeFoldTooltip(Lines *lines,const  Range &block, const ImRect &box, float maxY) : ActionableBox(box, maxY), m_lines(lines),  m_block(block), m_buttonRect(box), m_popupRect(box), m_lineNumbersID("##popupLineNumbers"),
            m_codeID("##popupText"), m_hoverBoxID("##codeFoldTooltip") {}

            void resetButtonRect() { setBox(m_buttonRect); }
            void usePopupRect() { setBox(m_popupRect); }
            void setButtonRect(const ImRect &rect) { m_buttonRect = rect; }
            void setPopupRect(const ImRect &rect) { m_popupRect = rect; }
            bool trigger() override;
            void callback() override;
        private:
            Lines *m_lines;
            Range m_block;
            ImRect m_buttonRect;
            ImRect m_popupRect;
        public:
            std::string m_lineNumbersID;
            std::string m_codeID;
            std::string m_hoverBoxID;
        };

        enum class TrimMode : u8 { TrimNone = 0, TrimEnd = 1, TrimStart = 2, TrimBoth = 3 };

        // A line of text in the pattern editor consists of three strings; the character encoding, the color encoding and the flags.
        // The char encoding is utf-8, the color encoding are indices to the color palette and the flags are used to override the colors
        // depending on priorities; e.g. comments, strings, etc.

        class LineIterator {
        public:
            friend class hex::ui::TextEditor;
            friend class hex::ui::TextEditor::Lines;
            LineIterator(const LineIterator &other) = default;
            LineIterator(strConstIter charsIter, strConstIter colorsIter, strConstIter flagsIter) : m_charsIter(charsIter), m_colorsIter(colorsIter), m_flagsIter(flagsIter) {}
            LineIterator() = default;

            char operator*();
            LineIterator &operator++();
            LineIterator &operator=(const LineIterator &other);
            bool operator!=(const LineIterator &other) const;
            bool operator==(const LineIterator &other) const;
            LineIterator operator+(i32 n);
            i32 operator-(LineIterator l);
        private:
            strConstIter m_charsIter;
            strConstIter m_colorsIter;
            strConstIter m_flagsIter;
        };

        static constexpr u8 delimiterShift = 4;
        static constexpr u8 mask = 0x0F;

        class Line {
        public:
            friend class TextEditor;

            // Flags are used in tabs, comments, directives and code block delimiters.
            // Starting from the left the first nibble stores delimiter flag values,
            // and the second nibble stores comment and directive flag values.

            // The first 2 bits determines if the flag is for a tab (0), comment (1),
            // a doc comment (2) or a directive (3). The last two bits determine
            // the type based on the first two bits.
            // 0  Line comment or directive argument
            // 1  tab start, Block comment or directive
            // 2  tab continuation, Global doc comment or directive deactivated

            enum class TabCommentDirectiveValues : u8 {
                NotATabCommentDirectiveFlag = 0,
                TabStart = 1,
                TabFiller = 2,
                LineComment = 4,
                BlockComment = 5,
                LineDocComment = 8,
                BlockDocComment = 9,
                GlobalDocComment = 10,
                DirectiveArgument = 12,
                DirectiveDirective = 13,
                DirectiveDeactivated = 14,
            };

            enum class DelimiterValues : u8 {
                // 1st bit: 0 active,      1 inactive
                // 2nd bit: 0 notActionable, 1 actionable
                // 3rd bit: 0 closed,      1 open
                // 4th bit: 0 end,         1 start

                NotADelimiterFlag = 0,
                EndClosedNotActionable = 1,
                ActiveMask = 1,
                EndClosedActive = 2,
                ActionableMask = 2,
                EndClosed = 3,
                StateMask = 4,
                EndOpenNotActionable = 5,
                EndOpenActive = 6,
                EndOpen = 7,
                PositionMask = 8,
                StartClosedNotActionable = 9,
                StartClosedActive = 10,
                StartClosed = 11,
                StartOpenNotActionable = 13,
                StartOpenActive = 14,
                StartOpen = 15,

            };

            union TabCommentDirectiveValue {
                TabCommentDirectiveValue() : m_value(TabCommentDirectiveValues::NotATabCommentDirectiveFlag) {}
                explicit TabCommentDirectiveValue(TabCommentDirectiveValues value) : m_value(value){}
                bool isTabStart() {return m_tabBits.m_type == TabCommentDirectiveValue::Type::Tab && m_tabBits.m_tabValue == TabValues::Start;}
                bool isTabCont() {return m_tabBits.m_type == TabCommentDirectiveValue::Type::Tab && m_tabBits.m_tabValue == TabValues::Filler;}
                bool isTab() {return isTabStart() || isTabCont();}
                bool isDirective() {return m_directiveBits.m_type == TabCommentDirectiveValue::Type::Directive;}
                bool isComment() { auto type = m_commentBits.m_type; return type == TabCommentDirectiveValue::Type::Comment || type == TabCommentDirectiveValue::Type::DocComment;}
                void setComment(bool isComment) {
                    m_commentBits.m_type = static_cast<TabCommentDirectiveValue::Type>(isComment);
                }

                bool isBlockComment() {
                    auto commentValue = m_commentBits.m_commentValue;
                    return isComment() && (commentValue == TabCommentDirectiveValue::CommentValues::Block || commentValue == TabCommentDirectiveValue::CommentValues::Global);
                }

                bool isSingleLineComment() {
                    auto commentValue = m_commentBits.m_commentValue;
                    return isComment() && (commentValue == TabCommentDirectiveValue::CommentValues::Line);
                }

                bool isDeactivatedDirective() { return isDirective() && m_directiveBits.m_directiveValue == TabCommentDirectiveValue::DirectiveValues::Deactivated; }


                enum class Type : u8 {
                    Tab = 0,
                    Comment = 1,
                    DocComment = 2,
                    Directive = 3
                };

                enum class TabValues : u8 {
                    Start = 1,
                    Filler = 2
                };

                enum class CommentValues : u8 {
                    Line = 0,
                    Block = 1,
                    Global = 2
                };
                enum class DirectiveValues : u8 {
                    Argument = 0,
                    Directive = 1,
                    Deactivated = 2
                };
                struct {
                    TabValues m_tabValue : 2;
                    Type m_type : 2;
                } m_tabBits;
                struct {
                    DirectiveValues m_directiveValue : 2;
                    Type m_type : 2;
                } m_directiveBits;
                struct {
                    CommentValues m_commentValue : 2;
                    Type m_type : 2;
                } m_commentBits;
                TabCommentDirectiveValues m_value: 4;

            };

            union DelimiterValue {
                DelimiterValue() : m_value(DelimiterValues::NotADelimiterFlag) {}
                explicit DelimiterValue(DelimiterValues value) : m_value(value){}
                bool isDelimiter() { return m_value != DelimiterValues::NotADelimiterFlag;}
                bool isActive() { return isDelimiter() && !m_bits.m_inactive; }
                void setActive(bool isActive) {m_bits.m_inactive = !isActive; }
                void switchActive() { if (isActive()) setActive(false); else setActive(true);}
                bool isOpen() { return isDelimiter() && m_bits.m_state; }
                void setOpen(bool isOpen) { m_bits.m_state = isOpen; }
                bool isStart() { return isDelimiter() && m_bits.m_position; }
                void setStart(bool isStart) { m_bits.m_position = isStart; }
                bool isActionable() { return isDelimiter() && m_bits.m_actionable; }
                void setActionable(bool isActionable) { m_bits.m_actionable = isActionable; }
                bool operator==(const DelimiterValue &other) const { return m_value == other.m_value; }

                struct {
                    bool m_inactive  : 1;
                    bool m_actionable : 1;
                    bool m_state     : 1;
                    bool m_position  : 1;
                } m_bits;
                DelimiterValues m_value: 4;
            };

            struct Flags {
                explicit Flags(u8 byte) :
                    m_delimiterFlags(static_cast<DelimiterValues>(byte >> delimiterShift)),
                    m_tabCommentDirectiveFlags(static_cast<TabCommentDirectiveValues>(byte & mask)){}

                Flags(DelimiterValue delimiterFlags, TabCommentDirectiveValue tabCommentDirectiveValue) : m_delimiterFlags(delimiterFlags), m_tabCommentDirectiveFlags(tabCommentDirectiveValue) {}
                Flags() : m_delimiterFlags(DelimiterValues::NotADelimiterFlag), m_tabCommentDirectiveFlags(TabCommentDirectiveValues::NotATabCommentDirectiveFlag) {}
                explicit operator u8() const { return (std::to_underlying(m_delimiterFlags.m_value) << delimiterShift) + std::to_underlying(m_tabCommentDirectiveFlags.m_value); }
                bool operator==(const Flags &other) const { return m_delimiterFlags.m_value == other.m_delimiterFlags.m_value && m_tabCommentDirectiveFlags.m_value == other.m_tabCommentDirectiveFlags.m_value; }
                Flags &operator=(u8 value) {m_delimiterFlags.m_value = static_cast<DelimiterValues>(value >> delimiterShift); m_tabCommentDirectiveFlags.m_value = static_cast<TabCommentDirectiveValues>(value & mask); return *this;}

                DelimiterValue m_delimiterFlags;
                TabCommentDirectiveValue m_tabCommentDirectiveFlags;
            };


            enum class LinePart : u8 { Chars, Utf8, Colors, Flags, DelimiterFlags, TabCommentDirectiveFlags, TabbedChars };

            Line() : m_lineMaxColumn(-1), m_lineIndex(-1) {}
            explicit Line(const char *line) : Line(std::string(line), -1) {}
            explicit Line(const std::string &line) : Line(line, -1) {}
            Line(const char *line, i32 lineIndex) : Line(std::string(line), lineIndex) {}
            Line(const std::string &line, i32 lineIndex) : m_chars(line), m_colors(std::string(line.size(), 0x00)), m_flags(std::string(line.size(), 0x00)), m_lineMaxColumn(indexColumn((i32) line.size())), m_lineIndex(lineIndex) {}
            Line(const Line &line) : m_chars(std::string(line.m_chars)), m_colors(std::string(line.m_colors)), m_flags(std::string(line.m_flags)), m_colorized(line.m_colorized), m_lineMaxColumn(line.m_lineMaxColumn), m_lineIndex(line.m_lineIndex) {}
            Line(Line &&line) noexcept : m_chars(std::move(line.m_chars)), m_colors(std::move(line.m_colors)), m_flags(std::move(line.m_flags)), m_colorized(line.m_colorized), m_lineMaxColumn(line.m_lineMaxColumn), m_lineIndex(line.m_lineIndex) {}
            Line(std::string chars, std::string colors, std::string flags) : m_chars(std::move(chars)), m_colors(std::move(colors)), m_flags(std::move(flags)), m_lineMaxColumn(indexColumn((i32) m_chars.size())), m_lineIndex(-1) {}

            [[nodiscard]] bool operator==(const Line &o) const;
            [[nodiscard]] bool operator!=(const Line &o) const;
            [[nodiscard]] i32 indexColumn(i32 stringIndex) const;
            i32 maxColumn();
            [[nodiscard]] i32 maxColumn() const;
            [[nodiscard]] i32 columnIndex(i32 column) const;
            [[nodiscard]] i32 textSize() const;
            [[nodiscard]] i32 textSize(u32 index) const;
            [[nodiscard]] ImVec2 intervalToScreen(Interval stringIndices) const;
            i32 lineTextSize(TrimMode trimMode = TrimMode::TrimNone);
            [[nodiscard]] i32 stringTextSize(const std::string &str) const;
            i32 textSizeIndex(float textSize, i32 position);
            Line trim(TrimMode trimMode = TrimMode::TrimNone);
            void print(i32 lineIndex, i32 maxLineIndex, std::optional<ImVec2> pos = std::nullopt);
            i32 leadingSpacesCount(i32 index);
            [[nodiscard]] LineIterator begin() const;
            [[nodiscard]] LineIterator end() const;
            LineIterator begin();
            LineIterator end();
            Line &operator=(const Line &line);
            Line &operator=(Line &&line) noexcept;
            [[nodiscard]] std::string::size_type size(LinePart part = LinePart::Chars) const;
            [[nodiscard]] char front(LinePart part = LinePart::Chars) const;
            [[nodiscard]] std::string frontUtf8(LinePart part = LinePart::Chars) const;
            void push_back(char c);
            [[nodiscard]] bool empty() const;
            [[nodiscard]] std::string substr(u64 start, u64 length = (u64) -1, LinePart part = LinePart::Chars) const;
            Line subLine(u64 start, u64 length = (u64) -1);
            [[nodiscard]] char operator[](u64 index) const;
            [[nodiscard]] char at(u64 index, LinePart part = LinePart::Chars) const;
            // C++ can't overload functions based on return type, so use any type other
            // than u64 to avoid ambiguity.
            std::string operator[](i64 column) const;
            [[nodiscard]] std::string at(i64 column) const;
            [[nodiscard]] std::string part(LinePart part) const;

            void setNeedsUpdate(bool needsUpdate);
            void append(const char *text);
            void append(char text);
            void append(const std::string &text);
            void append(const Line &line);
            void append(LineIterator begin, LineIterator end);
            void insert(LineIterator iter, const std::string &text);
            void insert(LineIterator iter, char text);
            void insert(LineIterator iter, strConstIter beginString, strConstIter endString);
            void insert(LineIterator iter, const Line &line);
            void insert(LineIterator iter, LineIterator beginLine, LineIterator endLine);
            void insert(u64 index, const std::string &text) { insert(begin() + index, text); }
            void erase(LineIterator begin);
            void erase(LineIterator begin, u64 count);
            void erase(i64 start, i64 length = -1);
            void clear();
            void setLine(const std::string &text);
            void setLine(const Line &text);
            [[nodiscard]] bool needsUpdate() const;
            bool isEndOfLine(i32 column);
            std::string::size_type findmatchFromIndex(std::string::size_type delimiterIndex, std::string::size_type lineIndex, std::set<TextEditor::Interval> &result);
            [[nodiscard]] bool inComment(u32 &columnIndex, bool onSameLine) const;
            [[nodiscard]] bool inString(u32 &columnIndex) const;
            [[nodiscard]] bool inCommentOrString(u32 &columnIndex, bool onSameLine) const;
            [[nodiscard]] std::string::size_type isFoldStart() const;
            [[nodiscard]] std::string::size_type isFoldEnd() const;
            [[nodiscard]] bool isFoldEndPoint() const;
            [[nodiscard]] std::string replaceSpacesWithTabs() const;
        private:
           std::string m_chars;
           std::string m_colors;
           std::string m_flags;
           bool m_colorized = false;
           i32 m_lineMaxColumn;
           i32 m_lineIndex;
        };

        using Ranges   = std::vector<Range>;
        using I32Vec   = std::vector<i32>;
        using Segments = std::vector<Coordinates>;

        class FoldedLine {
        public:
            friend class Lines;
            friend class TextEditor;

            FoldedLine() = default;
            explicit FoldedLine(Lines *lines);

            void insertCodeBlock(const Range &block);
            void removeCodeBlock(const Range &block);
            void loadSegments();
        private:
            Line m_foldedLine;
            Lines *m_lines{};
            Range m_full;
            i32 m_row{};
            std::string m_brackets;
            Ranges m_blocks;
            Ranges m_blocksToRemove;
            I32Vec m_ellipsisIndices;
            Segments m_foldedSegments;
            Segments m_unfoldedSegments;
            Coordinates m_cursorPosition;
            Range m_selection;
            bool m_built = false;
        };

        class MatchedDelimiter {
        public:
            friend class Lines;
            friend class TextEditor;

            enum class Direction : i8 {
                None = -2,
                PreviousFirst = -1,
                CurrentFirst = 0,
                PreviousOnly = 1,
                CurrentOnly = 2,
            };

            MatchedDelimiter() : m_nearCursor(0, 0), m_matched(0, 0) {}
            MatchedDelimiter(bool active, bool changed, bool nearIsOpen, const Coordinates &nearCursor, const Coordinates &matched) : m_active(active), m_changed(changed), m_nearIsStart(nearIsOpen), m_nearCursor(nearCursor), m_matched(matched) {}

            bool checkPosition(Lines *lines, const Coordinates &resultCoords);
            bool coordinatesNearDelimiter(Lines *lines, const Coordinates &from);
            bool cursorNearDelimiter(Lines *lines);
            Direction detectDirection(Lines *lines, const Coordinates &from);
            Line *getLine(Lines *lines, i32 lineIndex, bool folded = true);
            [[nodiscard]] bool isActive() const { return m_active; }
            [[nodiscard]] bool hasChanged() const { return m_changed; }
            void findMatchingDelimiter(Lines *lines);
            void switchActivePosition(Lines *lines, const Coordinates &position, bool state);
        private:
            bool m_active = false;
            bool m_changed = false;
            bool m_nearIsStart = false;
            Coordinates m_nearCursor{};
            Coordinates m_matched{};
        };

        class FoldSegment {
        public:
            friend class TextEditor;
            FoldSegment(Coordinates foldEnd, const Interval &segment) : m_foldEnd(foldEnd), m_segment(segment) {}
            bool operator==(const FoldSegment &o) const {
                return m_foldEnd == o.m_foldEnd && m_segment == o.m_segment;
            }
        private:
            Coordinates m_foldEnd;
            Interval m_segment;
        };

        struct Identifier     { Coordinates m_location; std::string m_declaration;};
        using Keywords      = std::unordered_set<std::string>;
        using Identifiers   = std::unordered_map<std::string, Identifier>;

        struct LanguageDefinition {
            using TokenRegexString = std::pair<std::string, PaletteIndex>;
            using TokenRegexStrings = std::vector<TokenRegexString>;
            using TokenizeCallback = bool (*)(strConstIter, strConstIter, strConstIter &, strConstIter &, PaletteIndex &);

            std::string m_name;
            Keywords m_keywords;
            Identifiers m_identifiers;
            Identifiers m_preprocIdentifiers;
            std::string m_singleLineComment, m_commentEnd, m_commentStart, m_globalDocComment, m_docComment, m_blockDocComment;
            char m_preprocChar = '#';
            bool m_autoIndentation = true;
            TokenizeCallback m_tokenize = {};
            TokenRegexStrings m_tokenRegexStrings;
            bool m_caseSensitive = true;

            LanguageDefinition() : m_keywords({}), m_identifiers({}), m_preprocIdentifiers({}), m_tokenRegexStrings({}) {}

            void setAutoIndentation(bool autoIndentation) { m_autoIndentation = autoIndentation; }
            static const LanguageDefinition &PatternLanguage();
            static const LanguageDefinition &ConsoleLog();
            static const LanguageDefinition &CPlusPlus();
            static const LanguageDefinition &HLSL();
            static const LanguageDefinition &GLSL();
            static const LanguageDefinition &C();
            static const LanguageDefinition &SQL();
            static const LanguageDefinition &AngelScript();
            static const LanguageDefinition &Lua();
        };

        class UndoRecord {
        public:
            friend class TextEditor;
            UndoRecord() = default;
            ~UndoRecord() = default;
            UndoRecord( std::string addedText,
                        Coordinates addedPlace,
                        std::string removedText,
                        Coordinates removedPlace,
                        EditorState before,
                        EditorState after);

            void undo(TextEditor *editor);
            void redo(TextEditor *editor);
            void clear();
        private:
            std::string m_addedText;
            Coordinates m_addedPlace;
            std::string m_removedText;
            Coordinates m_removedPlace;
            EditorState m_before;
            EditorState m_after;
        };

        class UndoAction {
        public:
            UndoAction() = default;
            ~UndoAction() = default;
            explicit UndoAction(UndoRecords undoRecords) : m_undoRecords(std::move(undoRecords)) {}
            void undo(TextEditor *editor);
            void redo(TextEditor *editor);
        private:
            UndoRecords m_undoRecords;
        };

        enum class FoldSymbol : u8 { Line, Up, Down, Square };

        using Flags                  = Line::Flags;
        using DelimiterValues        = Line::DelimiterValues;
        using TabCommentDirectiveValues = Line::TabCommentDirectiveValues;
        using CodeFolds              = std::map<Range, CodeFold>;
        using FoldSegments           = std::vector<FoldSegment>;
        using RowToFoldSegments      = std::map<i32, FoldSegments>;
        using UndoBuffer             = std::vector<UndoAction>;
        using FoldedLines            = std::map<i32, FoldedLine>;
        using UnfoldedLines          = std::vector<Line>;
        using FoldSymbols            = std::map<i32, FoldSymbol>;
        using StringVector           = std::vector<std::string>;
        using Blocks                 = std::set<Range>;
        using Token                  = pl::core::Token;
        using Tokens                 = std::vector<Token>;
        using SafeTokenIterator      = pl::hlp::SafeIterator<Tokens::const_iterator>;
        using RegexList              = std::vector<std::pair<std::regex, PaletteIndex>>;
        using ErrorMarkers           = std::map<Coordinates, std::pair<i32, std::string>>;
        using Breakpoints            = std::unordered_set<u32>;
        using BlockEdgeMap           = std::map<Coordinates,Coordinates>;
        using BlocksContained        = std::map<Range, Blocks>;
        using ErrorGotoBoxes         = std::map<Coordinates, ErrorGotoBox>;
        using CursorBoxes            = std::map<Coordinates, CursorChangeBox>;
        using ErrorHoverBoxes        = std::map<Coordinates, ErrorHoverBox>;
        using StringPair             = std::pair<std::string,std::string>;
        using BlockDelimiters        = std::map<Range,StringPair>;
        using BlockDelimiterRanges   = std::map<Range, Range>;
        using BlockEdgeLineMap       = std::multimap<i32,Coordinates>;
        using BlockProperty          = std::map<Range, bool>;
        using LineIndexToScreen      = std::map<i32,ImVec2>;
        using IndexMap               = std::map<i32,i32>;
        using RowCodeFoldTooltips    = std::map<i32,std::vector<CodeFoldTooltip>>;
        using DelimiterMap           = std::map<std::string, std::string>;

        // Code blocks are consecutive lines of source code enclosed by optional start and end lines.
        // All lines enclosed share a common default indentation defined by the indentation of the
        // enclosing lines plus one. Code blocks can be folded so that only the enclosing lines
        // are visible
        struct CodeBlocks {
            struct CodeBlock {
                Range m_block;
                std::pair<std::string,std::string> m_delimiters;
                Range m_delimiterRange;
                bool m_state{};
                bool m_isClosed{};
                bool m_isActionable{};
            };
            CodeBlocks() : m_blocks({}), m_starts({}), m_ends({}) {}
            void insert(const Range &block, bool isActionable, StringPair delimiters, Range delimiterRange, Lines *lines);
            void insert(const CodeBlock &block);
            void remove(const Range &block);
            CodeBlock get(const Range &block);
            Range insertBlockLine(i32 lineIndex);
            void clear() { m_blocks.clear(); m_starts.clear(); m_ends.clear(); m_startsLineMap.clear(); m_endsLineMap.clear(); m_delimiters.clear(); m_delimiterRanges.clear(); m_state.clear(); m_terminated.clear(); m_actionable.clear(); m_contained.clear(); m_closedFoldsInNotActionable.clear(); }
            void setBlocksContained();
            void insertInBlocksContained(const Range &what, const Range &where);
            void relocateEnd(const Range &block, const Coordinates &newEnd, bool isStart);
            // Block start and end coordinates ordered from smallest to largest. A block
            // is smaller if ot lies completely to the left or is contained inside the other block.
            // Blocks can only intersect if one contains the other.
            Blocks m_blocks;
            // Maps the starts to the ends
            BlockEdgeMap m_starts;
            // Maps the ends to the starts
            BlockEdgeMap m_ends;
            // Maps the start line to all block starts of blocks that start at that line
            BlockEdgeLineMap m_startsLineMap;
            // Maps the end line to all block ends of blocks that end at that line
            BlockEdgeLineMap m_endsLineMap;
            // Maps the block to the delimiter strings
            BlockDelimiters m_delimiters;
            BlockDelimiterRanges m_delimiterRanges;
            // True if fold is open false if closed
            BlockProperty m_state;
            // true if block defines end
            BlockProperty m_terminated;
            // true if block has delimiters that
            // can be highlighted when active.
            BlockProperty m_actionable;
            // maps all blocks to blocks contained in
            // that block that are not contained
            // in any other block except the global
            // scope
            BlocksContained m_contained;
            Blocks m_closedFoldsInNotActionable;
            //Blocks m_notColorized;
        };

        class Lines {
        public:
            enum class LineType : u8 { Auto, Unfolded, Folded };
            friend class TextEditor;
            Lines() : m_unfoldedLines({}), m_foldedLines({}), m_defines({}) {}

            Line &at(i32 index, Lines::LineType lineType = Lines::LineType::Auto);
            Line &operator[](i32 index);
            char at(Coordinates coordinates, Line::LinePart part = Line::LinePart::Chars, Lines::LineType lineType = Lines::LineType::Auto);
            char operator[](Coordinates coordinates);
            [[nodiscard]] i32 size() const;
            i32 unfoldedLineMaxColumn(i32 lineIndex) { return at(lineIndex, Lines::LineType::Unfolded).maxColumn(); }
            void colorizeRange(bool force = false);
            void setFlags(bool force = false);
            bool isEmpty();
            void moveToMatchedDelimiter(bool select = false);
            bool isTrueMatchingDelimiter();
            void clearErrorMarkers();
            void clearActionables();
            bool isEndOfLine(const Coordinates &coordinates);
            bool isEndOfFile(const Coordinates &coordinates);
            bool isEndOfLine();
            bool isStartOfLine() const;
            FindReplaceHandler *getFindReplaceHandler() {
                m_findReplaceHandler.setLines(this);
                return &m_findReplaceHandler;
            }
            void clearGotoBoxes() { m_errorGotoBoxes.clear(); }
            void clearCursorBoxes() { m_cursorBoxes.clear(); }
            void clearCodeFolds();
            void addClickableText(std::string text) { m_clickableText.push_back(text); }
            Breakpoints &getBreakpoints();
            void saveCodeFoldStates(std::string path);
            void applyCodeFoldStates(std::string path);
            float lineIndexToRow(i32 lineNumber);
            float rowToLineIndex(i32 row);
            void getRowSegments();
            void initializeCodeFolds(std::string path);
            bool updateCodeFolds();
            ImRect getBoxForRow(u32 lineNumber);
            void setFirstRow();
            i32 lineMaxColumn(i32 lineNumber);
            bool isMultiLineRow(i32 row);
            void enableCodeFolds(bool enable) { m_codeFoldsDisabled = !enable; };
            void moveRight(i32 amount = 1, bool select = false, bool wordMode = false);
            void moveLeft(i32 amount = 1, bool select = false, bool wordMode = false);
            void moveDown(i32 amount = 1, bool select = false);
            void moveUp(i32 amount = 1, bool select = false);
            void moveHome(bool select = false);
            void moveEnd(bool select = false);
            Ranges removeEmbeddedFolds();
            bool isLastLine(i32 lineIndex);
            bool isLastLine();
            Coordinates find(const std::string &text, const Coordinates &start, Line::LinePart part = Line::LinePart::Chars);
            Coordinates rfind(const std::string &text, const Coordinates &start, Line::LinePart part = Line::LinePart::Chars);
            Coordinates find_first_of(const std::string &text, const Coordinates &start, Line::LinePart part = Line::LinePart::Chars);
            Coordinates find_last_of(const std::string &text, const Coordinates &start, Line::LinePart part = Line::LinePart::Chars);
            void setRowToLineIndexMap();
            Coordinates lineCoordinates(const Coordinates &coordinates);
            Coordinates lineCoordinates(i32 lineIndex, i32 column);
            Range lineCoordinates(const Range &value);
            friend TextEditor::Coordinates Range::Coordinates::sanitize(Lines &lines);
            void appendLine(const std::string &value);
            void setSelection(const Range &selection);
            [[nodiscard]] Range getSelection() const;
            ImVec2 getLineStartScreenPos(float leftMargin, float lineNumber);
            ImVec2 &getCharAdvance() { return m_charAdvance; }
            Ranges getDeactivatedBlocks();
            StringPair getDeactivatedDelimiters(const Range &block, Range &delimiterRange);
            Blocks deactivatedFolds();
            std::string getSelectedText(Line::LinePart part = Line::LinePart::Chars);
            [[nodiscard]] StringVector getTextLines() const;
            void deleteSelection();
            void selectUsingEnd(bool select, const Coordinates &oldPos);
            void selectUsingStart(bool select, const Coordinates &oldPos);
            void resetInteractiveSelection();
            void resetSelection();
            void setTextChanged(bool value) { m_textChanged = value; }
            bool isTextChanged() { return m_textChanged; }
            void setLanguageDefinition(const LanguageDefinition &aLanguageDef);
            [[nodiscard]] const LanguageDefinition &getLanguageDefinition() const { return m_languageDefinition; }
            TextEditor::PaletteIndex getColorIndexFromFlags(Flags flags);
            void insertLine(i32 insertIndex, const std::string &text, bool indent = true);
            Coordinates lineIndexCoords(i32 lineNumber, i32 stringIndex);
            i32 insertTextAt(Coordinates &where, const std::string &value, bool indent = true);
            float getMaxDisplayedRow();
            float getGlobalRowMax();
            ImVec2 foldedCoordsToScreen(Coordinates coordinates);
            i32 lineCoordsIndex(const Coordinates &coordinates);
            i32 leadingSpacesCount(const Coordinates &from);
            void closeCodeFold(const Range &codeBlock, bool userTriggered = false);
            void openCodeFold(const Range &key);
            void removeCodeBlocks();
            ImVec2 indexCoordsToScreen(Coordinates indexCoords);
            void setImGuiChildIgnored(bool value) { m_ignoreImGuiChild = value; }
            bool isImGuiChildIgnored() const { return m_ignoreImGuiChild; }
            Interval indexScreenPosition(i32 lineIndex, Interval stringIndices);
            ImVec2 lineIndexToScreen(i32 lineIndex, Interval stringIndices);
            void updateLineInfo();
            void printCodeFold(const Range &key);
            void resetCursorBlinkTime();
            void setUnfoldIfNeeded(bool unfoldIfNeeded) {m_unfoldIfNeeded = unfoldIfNeeded;}
            std::string getRange(const Range &rangeToGet, Line::LinePart part = Line::LinePart::Utf8);
            void setCursorPosition(const Coordinates &position, bool unfoldIfNeeded = true, bool scrollToCursor = true);
            void setFocusAtCoords(const Coordinates &coords, bool ensureVisible = false);
            void ensureCursorVisible();
            Segments unfoldedEllipsisCoordinates(Range unfoldedSegment, Range blockCoordinates);
            Coordinates unfoldedToFoldedCoords(const Coordinates &coords);
            Coordinates foldedToUnfoldedCoords(const Coordinates &coords);
            void setScrollY();
            void setScrollX();
            void setScroll(ImVec2 scroll);
            [[nodiscard]] ImVec2 getScroll() const {return m_scroll;}
            Coordinates findPreviousWord(const Coordinates &from);
            Coordinates findNextWord(const Coordinates &from);
            void deleteRange(const Range &rangeToDelete);
            void clearBreakpointsChanged() { m_breakPointsChanged = false; }
            bool isBreakpointsChanged() { return m_breakPointsChanged; }
            static Coordinates stringIndexCoords(i32 strIndex, const std::string &input);
            static i32 stringCoordsIndex(const Coordinates &coords, const std::string &input);
            void refreshSearchResults();
            void setReadOnly(bool value) { m_readOnly = value; }
            void removeLines(Interval lines);
            void removeLine(i32 index);
            float textDistanceToLineStart(const Coordinates &from);
            std::string getText(Line::LinePart part = Line::LinePart::Utf8);
            void setCursorPosition();
            void setEditorState(const Coordinates &coordinates, bool setInteractiveStart = true);
            void ensureSelectionNotFolded();
            bool hasSelection();
            void addUndo(UndoRecords value);
            void insertText(const std::string &value);
            Interval findFoldInTokenInterval(Interval lineInterval, std::string &delimiter);
            Interval findBlockInTokenInterval(Interval tokenInterval, std::string &delimiterStart, std::string &delimiterEnd, Range &delimiterRange);
            void insertCodeBlock(i32 start, i32 end, i32 limit, const std::string &delimiters);
            Blocks nonActionableFolds(BlockDelimiters &delimiters, Interval interval = {0, s_largestI32}, bool localSearch = false);
            void nonActionableIndentBlocks(Interval interval = {0, s_largestI32}, bool localSearch = false);
            std::pair<i32,char> findBlockDelimiters(Interval tokenInterval, bool isOpenFound);
            void tokensFromSource();
            Coordinates findCommentEndCoord(i32 tokenId);
            bool skipParenthesis();
            bool isTokenIdValid(i32 tokenId);
            bool isLocationValid(Location location);
            Location getLocation(i32 tokenId);
            i32 getTokenId(Location location);
            i32 getTokenId(SafeTokenIterator tokenIterator);
            i32 getTokenId();
            void loadFirstTokenIdOfLine();
            i32 nextValidLineIndex(i32 lineIndex, i32 from = 1);
            i32 previousValidLineIndex(i32 lineIndex, i32 from = 1);
            void setAllCodeFolds(std::string path);
            void advanceToNextLine(i32 &lineIndex, i32 &currentTokenId, Location &location);
            void incrementTokenId(i32 &lineIndex, i32 &currentTokenId, Location &location);
            void moveToStringIndex(i32 stringIndex, i32 &currentTokenId, Location &location);
            void resetToTokenId(i32 &lineIndex, i32 &currentTokenId, Location &location);
            i32 findNextDelimiter(bool openOnly);
            void resetCodeFoldStates();
            void insertCharacter(ImWchar character);
            void paste(const char *clipText);
            void insertTab(bool shift);
            void insertNewline();
            void openFoldsWhenTyping();
            [[nodiscard]] i32 getTabSize() const { return m_tabSize; }
            void setTabSize(i32 tabSize);
            void setOverwrite(bool value) { m_overwrite = value; }
            [[nodiscard]] bool isOverwrite() const { return m_overwrite; }
            i32 getLineIndentation(i32 lineIndex);
            void backspace(bool undoSelectionFromState = true);
            void advance(Coordinates &coordinates);
            Coordinates findWordStart(const Coordinates &from);
            Coordinates findWordEnd(const Coordinates &from);
            void setAutocompleteDelimiters(bool enable) { m_autocompleteDelimiters = enable; }
            [[nodiscard]] bool getAutocompleteDelimiters() const { return m_autocompleteDelimiters; }
            void setIndentBlocks();
            void swapSelectionEnds();
            void setCdeFoldMaps();
            void indentSelection();
            void indentSelection(const Range &selection);
            Range selectLinesRange(Interval interval);
            Range selectLineRange(i32 lineIndex);
            void initializeLineInfo(u32 size);
            void appendLineInfo();
            void appendLines(std::vector<std::string> lines);
            bool hasBreakpoint(i32 lineIndex) {return m_breakpoints.contains(lineIndex);}
            void setBreakpoint(i32 lineIndex, bool hasBreakpoint);
            void toggleBreakpoint(i32 lineIndex);
            void findDelimiters(Range block = {{0,0},{s_largestI32, s_largestI32}},  bool localSearch = false);
            std::set<TextEditor::Interval> findLineDelimiterMatches(i32 lineIndex);
            void setErrorMarkers(ErrorMarkers markers);
            bool isBlockTerminated(Range block) { if (m_codeBlocks.m_terminated.contains(block)) return m_codeBlocks.m_terminated[block]; return false; }
            bool isIndentBlockActionable(Range block) { if (m_codeBlocks.m_actionable.contains(block)) return m_codeBlocks.m_actionable[block]; return false; }
            Range findCommentRange(Coordinates position);
            Coordinates findCommentEdge(Coordinates position, i8 direction);
            bool inCommentOrString(Coordinates &coordinates);
            void findIndentBlocksLocally(Range block);
            void findIndentBlocks();
            [[nodiscard]] CodeBlocks getCodeBlocks() const { return m_codeBlocks; }
            void calculateLineIndentations();
            void setLineIndentationForBlock(const Range &block, i32 indentation);
            void setLineIndentationForBlockInterior(const Range &block, i32 indentation, bool braces);
            void validateCodeBlocks();
            Coordinates findOpenComment(Coordinates from);
            void colorizeLines(i32 startLine, i32 endLine);
            void requestUseSavedFoldStates() { m_useSavedFoldStatesRequested = true; }
            void flagsFromState();
            void stateFromFlags();
            bool wasLineMoved(i32 lineIndex);
            i32 firstMovedLineIndex();
            void resetMovedLines(i32 lineIndex);
            void syncBlockEnds();
            i32 recurse(i32 firstNotMoved, i32 lastMoved);
            Range insertOrRemoveBlockLines(Interval lineInterval, bool insert);
            Interval getTokenInterval(Range range);
            void selectWordUnderCursor();
            StringPair commentTokens(TabCommentDirectiveValues flag);
            [[nodiscard]] bool isBlank(i32 lineIndex) const;
            void setBreakpoints(const Breakpoints &breakpoints);
            std::string getColors(i32  lineIndex);
            std::string getColors(const Line &line);
            i32 getLeadingLineSpaces(i32 lineIndex) { if (lineIndex < 0 || lineIndex >= (i32)m_leadingLineSpaces.size()) return 0; return m_leadingLineSpaces[lineIndex]; };
            void setUseSpacesForTabs(bool value) { m_useSpacesForTabs = value; }
            bool usingSpacesForTabs() const { return m_useSpacesForTabs; }
            void replaceTabsWithSpaces(i32 lineIndex);
            std::string replaceSpacesWithTabs(i32 lineIndex);
            std::string preprocessText(const std::string &code);
            Coordinates sourceIndexCoords(i32 strIndex);
            Range selectionIndexCoords(i32 startIndex, i32 size);
            i32 sourceCoordsIndex(const Coordinates &coordinates);
            void drawSelectedText(Range selection, i32 lineIndex, ImVec2 contentSize, std::function<void(ImVec2 startScreePos, Interval selectionXInterval)> drawFunction);
            void useSpacesForIndentation();
            void useTabsForIndentation();
            void updateLeadingLineSpaces(i32 oldTabSize, i32 newTabSize);
            Coordinates avoidTabFiller(const Coordinates &from);

            template<typename T> T *getValue(i32 index);
            void next(i32 count = 1);
            bool begin();
            void partBegin();
            void reset();
            void partReset();
            bool resetIfFailed(bool value);
            constexpr static u32 Normal = 0;
            constexpr static u32 Not    = 1;
            template<auto S = Normal> bool sequenceImpl();
            template<auto S = Normal> bool matchOne(const Token &token);
            template<auto S = Normal> bool sequenceImpl(const auto &... args);
            template<auto S = Normal> bool sequence(const Token &token, const auto &... args);
            bool isValid();
            bool peek(const Token &token, i32 index = 0);

            friend bool Coordinates::operator==(const Coordinates &o) const;
            friend bool Coordinates::operator!=(const Coordinates &o) const;
            friend bool Coordinates::operator<(const Coordinates &o) const;
            friend bool Coordinates::operator>(const Coordinates &o) const;
            friend bool Coordinates::operator<=(const Coordinates &o) const;
            friend bool Coordinates::operator>=(const Coordinates &o) const;
            friend Coordinates Coordinates::operator+(const Coordinates &o) const;
            friend Coordinates Coordinates::operator-(const Coordinates &o) const;
            friend Coordinates Coordinates::operator+(const std::string &o) const;
            friend Coordinates Coordinates::operator-(const std::string &o) const;

        private:
            void createNewLines(i32 index, const std::vector<std::string> &lines);
            Line &createNewLine(i32 index, const std::string &text = "");
            UnfoldedLines m_unfoldedLines;
            FoldedLines m_foldedLines;
            FoldSymbols m_rowToFoldSymbol;
            MatchedDelimiter m_matchedDelimiter;
            bool m_colorizerEnabled = true;
            bool m_semanticHighlighting = true;
            StringVector m_defines;
            FindReplaceHandler m_findReplaceHandler;
            RowToFoldSegments m_rowToFoldSegments;
            EditorState m_state;
            UndoBuffer m_undoBuffer;
            I32Vec m_leadingLineSpaces;
            std::vector<float> m_lineIndentation;
            i32 m_undoIndex = 0;
            Breakpoints m_breakpoints;
            ErrorMarkers m_errorMarkers;
            ErrorHoverBoxes m_errorHoverBoxes;
            ErrorGotoBoxes m_errorGotoBoxes;
            CursorBoxes m_cursorBoxes;
            CodeFolds m_codeFolds;
            Range m_codeFoldHighlighted;
            bool m_codeFoldsDisabled = false;
            IndexMap m_rowToLineIndex;
            IndexMap m_lineIndexToRow;
            ImVec2 m_cursorScreenPosition;
            ImVec2 m_lineNumbersStartPos;
            LineIndexToScreen m_lineIndexToScreen;
            IndexMap m_multiLinesToRow;
            RowCodeFoldTooltips m_rowCodeFoldTooltips;
            Range m_interactiveSelection;
            StringVector m_clickableText;
            float m_topRow = 0.0F;
            bool m_setTopRow = false;
            float m_topRowToSet = 0.0F;
            bool m_restoreSavedFolds = true;
            ImVec2 m_charAdvance;
            float m_leftMargin = 0.0F;
            float m_topMargin = 0.0F;
            float m_lineNumberFieldWidth = 0.0F;
            bool m_textChanged = false;
            LanguageDefinition m_languageDefinition;
            RegexList m_regexList;
            float m_numberOfLinesDisplayed = 0;
            bool m_withinRender = false;
            bool m_initializedCodeFolds = false;
            bool m_ignoreImGuiChild = false;
            std::string m_title;
            bool m_unfoldIfNeeded = false;
            bool m_scrollToCursor = false;
            Coordinates m_focusAtCoords;
            bool m_updateFocus = false;
            float m_oldTopMargin = 0.0F;
            float m_scrollXIncrement = 0.0F;
            bool m_setScrollX = false;
            float m_scrollYIncrement = 0.0F;
            bool m_setScrollY = false;
            bool m_breakPointsChanged = false;
            bool m_readOnly = false;
            u64 m_startTime = 0;
            bool m_codeFoldsChanged = false;
            bool m_saveCodeFoldStateRequested = false;
            bool m_useSavedFoldStatesRequested = false;
            Tokens m_tokens;
            SafeTokenIterator m_curr;
            SafeTokenIterator m_startToken, m_originalPosition, m_partOriginalPosition;
            I32Vec m_firstTokenIdOfLine;
            CodeBlocks m_codeBlocks;
            i32 m_cachedGlobalRowMax{};
            bool m_globalRowMaxChanged = true;
            i32 m_tabSize = 4;
            bool m_overwrite = false;
            bool m_autocompleteDelimiters = true;
            bool m_useSpacesForTabs = true;
            std::string m_source;
            bool m_setScroll = false;
            ImVec2 m_scroll;
            bool m_hasHorizScroll = false;
            bool m_hasVertScroll = false;
            float m_maxY = 0.0F;
        };

        using Palette = std::array<ImU32, (u64) PaletteIndex::Max>;
        TextEditor();
        ~TextEditor();
        void setPath(std::string path) { m_path = std::move(path); }
        std::string getPath() {return m_path;}

    private:
// Rendering
        ImVec2 underWavesAt(ImVec2 pos, i32 nChars, ImColor color = ImGui::GetStyleColorVec4(ImGuiCol_Text), const ImVec2 &size_arg = ImVec2(0, 0));
        void renderText(const ImVec2 &textEditorSize);
    public:
        TextEditor::Coordinates nextCoordinate(TextEditor::Coordinates coordinate);
       // bool testFoldMaps(TextEditor::Range toTest);
        void setTabSize(i32 value) { m_tabSize = value; m_lines.setTabSize(value); };
        float getPageSize() const;
        void render(const char *title, const ImVec2 &size = ImVec2(), bool border = false);
        float getTopLineNumber();
        float getMaxLineNumber();
        void setShowCursor(bool value) { m_showCursor = value; }
        void setShowLineNumbers(bool value) { m_showLineNumbers = value; }
        void setShowWhitespaces(bool value) { m_showWhitespaces = value; }
        bool isShowingWhitespaces() const { return m_showWhitespaces; }
        void setUseSpacesForTabs(bool value) { m_lines.setUseSpacesForTabs(value); }
        bool usingSpacesForTabs() const { return m_lines.usingSpacesForTabs(); }
        i32 getTabSize() const { return m_lines.getTabSize(); }
        ImVec2 &getCharAdvance() { return m_lines.getCharAdvance(); }
        void addClickableText(const std::string &text) {m_lines.addClickableText(text); }
        void setErrorMarkers(ErrorMarkers markers) { m_lines.m_errorMarkers = std::move(markers); }
        Breakpoints &getBreakpoints() { return m_lines.getBreakpoints(); }
        void setBreakpoints(const Breakpoints &markers);
        void setLongestLineLength(u64 line) { m_longestLineLength = line; }
        u64 getLongestLineLength() const { return m_longestLineLength; }
        void setTopMarginChanged(i32 newMargin);
        ImVec2 coordsToScreen(Coordinates coordinates);
        bool isBreakpointsChanged() { return m_lines.isBreakpointsChanged(); }
        void clearBreakpointsChanged() { m_lines.clearBreakpointsChanged(); }
        float screenPosToRow(const ImVec2 &position) const;
        float rowToLineIndex(i32 row);
        float lineIndexToRow(i32 lineNumber);
        void clearErrorMarkers();
        void clearActionables() { m_lines.clearActionables();}
        void setDisableCodeFolds(bool disable) { m_lines.m_codeFoldsDisabled = disable; }
        void pushClipRect(bool clipWidth, bool clipDrawList = false);
        static void strikeLineAt(ImVec2 pos, float width, ImColor color);
// Highlighting
    private:
        void preRender();
        void drawSelection(float row, ImVec2 textEditorSize, ImDrawList *drawList);
        void renderBottomHorizontal(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderTopHorizontal(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderPointingDown(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderPointingUp(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderVerticals(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderSquare(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderMinus(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderPlus(ImVec2 lineStartScreenPos, ImDrawList *drawList, float boxSize, float verticalMargin, i32 color);
        void renderCodeFolds(i32 row, ImDrawList *drawList, i32 color, FoldSymbol state);
        void drawLineNumbers(float lineNumber);
        void drawBreakpoints(float lineIndex, const ImVec2 &contentSize, ImDrawList *drawList, std::string title);
        void drawCodeFolds(float lineIndex, ImDrawList *drawList);
        void drawCursor(float lineIndex, const ImVec2 &contentSize, bool focused, ImDrawList *drawList);
        void drawButtons(float lineNumber);
        void drawText(Coordinates &lineStart, u32 tokenLength, unsigned char color);
        i64 drawColoredText(i32 lineIndex, const ImVec2 &textEditorSize);
        void drawBlockIndicators(ImDrawList *drawList);
        void drawMatchedDelimiter();
        void postRender(float row, std::string textWindowName);
        ImVec2 calculateCharAdvance() const;
        void openCodeFoldAt(Coordinates line);
    public:
        static const Palette &getPalette();
        static void setPalette(const Palette &value);
        static const Palette &getDarkPalette();
        static const Palette &getLightPalette();
        static const Palette &getRetroBluePalette();
        void setNeedsUpdate(i32 line, bool needsUpdate);
        void setColorizedLine(i64 line, const std::string &tokens, bool colorsChanged);
        void setEnableHighlighting(bool enable);
        void setEnableSemanticHighlighting(bool enable);
//Editing
    private:
        void insertCharacter(ImWchar character) { m_lines.insertCharacter(character); }
    public:
        void deleteWordLeft();
        void deleteWordRight();
        void backspace(bool undoSelectionFromState = true) { m_lines.backspace(undoSelectionFromState); };
        bool canUndo();
        bool canRedo() const;
        void undo();
        void redo();
        void copy();
        void cut();
        void paste();

        /**
         * @brief Comments or uncomments the selected lines, or the line of the cursor
         */
        void toggleLineComment();
        void deleteChar();
        void setReadOnly(bool value) { m_lines.setReadOnly(value); };
        void appendLine(const std::string &value);
        void setOverwrite(bool value) { m_lines.setOverwrite(value); }
        bool isOverwrite() const { return m_lines.isOverwrite(); }
        void setText(const std::string &text, bool undo = false);
        void setImGuiChildIgnored(bool value) { m_lines.setImGuiChildIgnored(value); }
        StringVector getTextLines() const;
        void setLanguageDefinition(const LanguageDefinition &aLanguageDef) { m_lines.setLanguageDefinition(aLanguageDef); }
        std::string getLineText(i32 line);
        void setTextChanged(bool value) { m_lines.setTextChanged(value); }
        std::string getText(Line::LinePart part = Line::LinePart::Utf8) { return m_lines.getText(part); }
        void addUndo(UndoRecords value) { m_lines.addUndo(value); }
        bool isTextChanged() { return m_lines.isTextChanged(); }
        void setHandleMouseInputs(bool value) { m_handleMouseInputs = value; }
        bool isHandleMouseInputsEnabled() const { return m_handleKeyboardInputs; }
        void setHandleKeyboardInputs(bool value) { m_handleKeyboardInputs = value; }
        bool isHandleKeyboardInputsEnabled() const { return m_handleKeyboardInputs; }
        Lines &getLines() { return m_lines; }
        const Lines &getLines() const { return m_lines; }
        void setAutoIndent(bool value) {
            auto &langDef = const_cast<LanguageDefinition&>(m_lines.getLanguageDefinition());
            langDef.setAutoIndentation(value);
        }
        void setAutocompleteDelimiters(bool value) { m_lines.setAutocompleteDelimiters(value); }
        bool getAutocompleteDelimiters() const { return m_lines.getAutocompleteDelimiters(); }
        void reset();
        void useSpacesForIndentation();
        void useTabsForIndentation();
// Navigating
    private:
        Coordinates lineCoordinates(const Coordinates &value);
        Coordinates lineCoordinates(i32 lineIndex, i32 column);
        Range lineCoordinates(const Range &value);
        void advance(Coordinates &coordinates) { m_lines.advance(coordinates); }
        Coordinates findWordStart(const Coordinates &from) { return m_lines.findWordStart(from); };
        Coordinates findWordEnd(const Coordinates &from) { return m_lines.findWordEnd(from); };


    public:
        void jumpToLine(i32 line = -1);
        void jumpToCoords(const Coordinates &coords);
        void moveUp(i32 amount = 1, bool select = false);
        void moveDown(i32 amount = 1, bool select = false);
        void moveLeft(i32 amount = 1, bool select = false, bool wordMode = false);
        void moveRight(i32 amount = 1, bool select = false, bool wordMode = false);
        void moveTop(bool select = false);
        void moveBottom(bool select = false);
        void moveHome(bool select = false);
        void moveEnd(bool select = false);
        void moveToMatchedDelimiter(bool select = false);
        void setCursorPosition(const Coordinates &position, bool unfoldIfNeeded = true, bool scrollToCursor = true) {
            m_lines.setCursorPosition(position, unfoldIfNeeded, scrollToCursor);
        };
        Coordinates getCursorPosition() { return m_lines.lineCoordinates(m_lines.m_state.m_cursorPosition); }
        void setFocus(bool scrollTOCursor);

//Support
    private:
        void handleKeyboardInputs();
        void handleMouseInputs();
    public:
        void setSelection(const Range &selection);
        Range getSelection() const;
        void selectWordUnderCursor();
        void selectLineUnderCursor();
        void selectAll();
        bool hasSelection() { return m_lines.hasSelection(); }
        std::string getSelectedText() { return m_lines.getSelectedText(); }
        void swapSelectionEnds();
        i32 getTotalLines() const;
        FindReplaceHandler *getFindReplaceHandler() { return m_lines.getFindReplaceHandler(); }
        void setSourceCodeEditor(TextEditor *editor) { m_sourceCodeEditor = editor; }
        bool raiseContextMenu() { return m_raiseContextMenu; }
        void clearRaiseContextMenu() { m_raiseContextMenu = false; }
        TextEditor *getSourceCodeEditor();
        void codeFoldExpand(i32 level=1, bool recursive=false, bool all=false);
        void codeFoldCollapse(i32 level=1, bool recursive=false, bool all=false);
        i32 getCodeFoldLevel(i32 line) const;
        //void computeLPSArray(const std::string &pattern, Indices & lps);
        //Indices KMPSearch(const std::string& text, const std::string& pattern);
        bool isEmpty();

// utf8
    private:
        Coordinates screenPosCoordinates(const ImVec2 &position);
    public:
        static i32 imTextCharToUtf8(char *buffer, i32 buf_size, u32 c);
        static void imTextCharToUtf8(std::string &buffer, u32 c);
        static i32 utf8CharLength(uint8_t c);
        static i32 stringCharacterCount(const std::string_view &str, i32 stringIndex = -1);
        static i32 stringByteCount(const std::string_view &str, i32 lineColumn = -1);
        static i32 stringLeadingSpacesCount(const std::string_view &str, i32 stringIndex = 0);
        Coordinates lineCoordsToIndexCoords(const Coordinates &coordinates);
    private:
        inline static  std::string m_path;
        float m_lineSpacing = 1.0F;
        Lines m_lines;
        float m_newTopMargin = 0.0F;
        bool m_topMarginChanged = false;
        inline static i32 m_tabSize = 4;
        bool m_overwrite = false;
        u64 m_longestDrawnLineLength = 0;
        float m_topLineNumber = 0.0F;
        bool m_showWhitespaces = false;
        u64 m_longestLineLength = 0;
        bool m_handleKeyboardInputs = true;
        bool m_handleMouseInputs = true;
        bool m_drawMatchedBracket = false;

        TextEditor *m_sourceCodeEditor = nullptr;
        float m_shiftedScrollY = 0;
        float m_scrollOffset = 0;
        float m_maxScroll =0;
        bool m_scrollFromLines = false;
        bool m_newMouseWheel = false;
        float m_lastClick = -1.0F;
        bool m_showCursor = true;
        bool m_showLineNumbers = true;
        bool m_raiseContextMenu = false;
        bool m_scrollX = false;
        bool m_scrollY = true;


        inline static       Palette     s_palette               = {};
        inline static const Line        s_emptyLine             = Line();
        inline static const std::string s_openDelimiters        = "([{<";
        inline static const std::string s_closeDelimiters       = ")]}>";
        inline static const std::string s_delimiters            = "()[]{}<>";
        inline static const std::string s_delimiterSeparators   = "()[]{}";
        inline static const std::string s_delimiterOperators    = "<>";
        inline static       DelimiterMap s_delimiterMap        = {{"(",")"},{"[","]"},{"{","}"},{"<",">"},{"/*","*/"},{"/**","*/"},{"/*!","*/"},{"//","\n"},{"///","\n"},{"#ifdef","#endif"},{"#ifndef","#endif"},
                                                                   {"if","\n"},{"else","\n"},{"for","\n"},{"while","\n"},{"#include","\n"},{"import","\n"}};
        inline static const i32         s_smallestI32           = std::numeric_limits<i32>::min(); // 0x80000000
        inline static const i32         s_largestI32            = std::numeric_limits<i32>::max(); // 0x7FFFFFFF
        inline static const Coordinates Invalid                 = Coordinates(s_smallestI32, s_smallestI32);
        inline static const Coordinates InvalidEndCoordinates   = Coordinates(s_largestI32, s_largestI32);
        inline static const Interval    InvalidInterval         = Interval(s_smallestI32, s_largestI32);
        inline static const Range       InvalidRange            = Range(Invalid, InvalidEndCoordinates);
        inline static const Range       s_globalScope           = Range({s_smallestI32,0},{s_largestI32, 0});
        inline static const i32         s_cursorBlinkInterval   = 1200;
        inline static const i32         s_cursorBlinkOnTime     = 800;

        inline static const std::string s_blockStart            = {static_cast<char>(std::to_underlying(DelimiterValues::StartOpen)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::StartClosed)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::StartOpenActive)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::StartClosedActive)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::StartOpenNotActionable)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::StartClosedNotActionable))};
        inline static const Flags       s_startOpen             = Flags(s_blockStart[0] << delimiterShift);
        inline static const Flags       s_startClosed           = Flags(s_blockStart[1] << delimiterShift);
        inline static const Flags       s_startOpenActive       = Flags(s_blockStart[2] << delimiterShift);
        inline static const Flags       s_startClosedActive     = Flags(s_blockStart[3] << delimiterShift);
        inline static const Flags      s_startOpenNotActionable = Flags(s_blockStart[4] << delimiterShift);
        inline static const Flags    s_startClosedNotActionable = Flags(s_blockStart[5] << delimiterShift);

        inline static const std::string s_blockEnd              = {static_cast<char>(std::to_underlying(DelimiterValues::EndOpen)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::EndClosed)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::EndOpenActive)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::EndClosedActive)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::EndOpenNotActionable)),
                                                                   static_cast<char>(std::to_underlying(DelimiterValues::EndClosedNotActionable))};
        inline static const Flags       s_endOpen               = Flags(s_blockEnd[0] << delimiterShift);
        inline static const Flags       s_endClosed             = Flags(s_blockEnd[1] << delimiterShift);
        inline static const Flags       s_endOpenActive         = Flags(s_blockEnd[2] << delimiterShift);
        inline static const Flags       s_endClosedActive       = Flags(s_blockEnd[3] << delimiterShift);
        inline static const Flags       s_endOpenNotActionable  = Flags(s_blockEnd[4] << delimiterShift);
        inline static const Flags      s_endClosedNotActionable = Flags(s_blockEnd[5] << delimiterShift);

        inline static Line Ellipsis = Line({'.','.','.'},{(i32)TextEditor::PaletteIndex::Operator,(i32)TextEditor::PaletteIndex::Operator,(i32)TextEditor::PaletteIndex::Operator},{0,0,0});
        inline static std::map<char, std::pair<Token, Token>> s_delimiterTokens = {
                {'{', {pl::core::tkn::Separator::LeftBrace, pl::core::tkn::Separator::RightBrace}},
                {'[', {pl::core::tkn::Separator::LeftBracket, pl::core::tkn::Separator::RightBracket}},
                {'(', {pl::core::tkn::Separator::LeftParenthesis, pl::core::tkn::Separator::RightParenthesis}},
                {'<', {pl::core::tkn::Operator::BoolLessThan, pl::core::tkn::Operator::BoolGreaterThan}}
        };
    };

    bool tokenizeCStyleCharacterLiteral(strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end);
    bool tokenizeCStyleIdentifier(      strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end);
    bool tokenizeCStyleSeparator(       strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end);
    bool tokenizeCStyleOperator(        strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end);
    bool tokenizeCStyleString(          strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end);
    bool tokenizeCStyleNumber(          strConstIter in_begin, strConstIter in_end, strConstIter &out_begin, strConstIter &out_end);

}