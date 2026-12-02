#include <hex/test/tests.hpp>


#include <ui/text_editor.hpp>
#include <content/views/view_pattern_editor.hpp>

#define TEST_ASSERT_INDENTATION_LEVEL(l) TEST_ASSERT(lines.getLeadingLineSpaces(editor.getCursorPosition().getLine()) == l)

using TextEditor = hex::ui::TextEditor;

TEST_SEQUENCE("AutoIndent") {
    // test values other than default.
    const u32 tabSize = 3;
    // simulate shit key pressed
    bool shift = false;

    // set text editor and helper
    TextEditor editor;
    auto &lines = editor.getLines();

    // editor settings.
    auto setupEditor = ([&]() {
        editor.setTabSize(tabSize);
        editor.setLanguageDefinition(TextEditor::LanguageDefinition::PatternLanguage());
    });

    // minimal processing that permits running the tests.
    auto updateEditor = [&] () {
        lines.setFlags(true);
        lines.updateLineInfo();
        lines.setAllCodeFolds(std::fs::current_path().generic_string() + "/tests/test_data/code_folds.txt");
    };

    auto insertText = [&] (const std::string &text) {
        lines.insertText(text);
        updateEditor();
    };

    auto insertCharacter = [&] (char c) {
        if (c == '\n')
            lines.insertNewline();
        else if (c == '\t')
            lines.insertTab(shift);
        else if (c == '\b')
            editor.backspace();
        else
            lines.insertCharacter(c);
        updateEditor();
    };

    setupEditor();

    editor.reset();

    // smart auto indent knows about delimited blocks.
    // While fold blocks need both a start and an end
    // indent blocks only need a start.
    insertText("if (true) {");

    // align new indentation correctly when adding new lines
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);

    insertText("u8 a;");
    // Alignment is kept when more lines are added
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);

    // alignment can be overridden
    insertText("u8 b;");
    lines.moveHome();
    insertText("  ");
    lines.moveEnd();
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(tabSize + 2);

    // auto indents closing delimiters
    insertCharacter('}');
    TEST_ASSERT_INDENTATION_LEVEL(0);

    lines.moveLeft();
    insertCharacter('\b');

    // with cursor indicated by | we have
    // u8 b;|}  pressing enter  also indents
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(0);

    editor.reset();

    // Smart auto indent knows about blocks with no delimiters
    insertText("if (true)");
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);

    // Align only the next statement.
    insertText("u8 a;");
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(0);

    editor.reset();

    // enter/backspace round trip
    insertText("if (true) {");
    auto saved = editor.getCursorPosition();
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);
    // 1 backspace removes 1 tab of spaces
    insertCharacter('\b');
    TEST_ASSERT(editor.getCursorPosition() == saved);
    insertCharacter('\n');
    insertText("for (s32 i = 0, i < 10, i += 1 ) {");
    saved = editor.getCursorPosition();
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(2 * tabSize);
    // 1 backspace removes 2 tabs of spaces
    insertCharacter('\b');
    TEST_ASSERT(editor.getCursorPosition() == saved);

    editor.reset();

    // Pastes are automatically indented in the
    // pasted location.
    insertText("namespace N {\n");
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);
    insertText("struc T {\n");
    TEST_ASSERT_INDENTATION_LEVEL(2 * tabSize);
    insertText("if (true)\n");
    TEST_ASSERT_INDENTATION_LEVEL(3 * tabSize);
    insertText("u8 a;\n");
    TEST_ASSERT_INDENTATION_LEVEL(2 * tabSize);
    insertText("u8 b;\n");
    insertText("}\n");
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);
    insertText("}\n");
    TEST_ASSERT_INDENTATION_LEVEL(0);
    editor.selectAll();
    shift = true;
    // each shift-tab rempves one indentation level from selection
    insertCharacter('\t');insertCharacter('\t');insertCharacter('\t');
    shift = false;
    // All lines mow start at column zero.
    editor.cut();
    editor.paste();
    updateEditor();
    editor.moveUp();
    TEST_ASSERT_INDENTATION_LEVEL(0);
    editor.moveUp();
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);
    editor.moveUp();
    TEST_ASSERT_INDENTATION_LEVEL(2 * tabSize);
    editor.moveUp();
    TEST_ASSERT_INDENTATION_LEVEL(3 * tabSize);
    editor.moveUp();
    TEST_ASSERT_INDENTATION_LEVEL(2 * tabSize);
    editor.moveUp();
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);
    editor.moveUp();
    TEST_ASSERT_INDENTATION_LEVEL(0);

    editor.reset();

    // incomplete statements get indentation until completed
    insertText("u8 a =");
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(tabSize);
    insertText(" 1;");
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(0);

    editor.reset();

    // stacking delimiters.
    insertText("struct T {\n} [[");
    insertCharacter('\n');
    TEST_ASSERT_INDENTATION_LEVEL(2 * tabSize);
    insertCharacter(']');
    insertCharacter(']');
    insertCharacter(';');
    TEST_ASSERT_INDENTATION_LEVEL(0);

    TEST_SUCCESS();
};