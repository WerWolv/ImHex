#include <hex/test/tests.hpp>


#include <ui/text_editor.hpp>
#include <content/views/view_pattern_editor.hpp>

using TextEditor = hex::ui::TextEditor;
using Line = hex::ui::TextEditor::Line;

TEST_SEQUENCE("TabsAndSpaces") {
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
       editor.setUseSpacesForTabs(false);
       editor.setLanguageDefinition(TextEditor::LanguageDefinition::PatternLanguage());
    });

    // minimal processing that permits running the tests.
    auto updateEditor = [&] () {
       lines.setFlags(true);
       lines.updateLineInfo();
       lines.setAllCodeFolds(std::fs::current_path().generic_string() + "/tests/test_data/code_folds.txt");
       // simulates writing file to disk and reading it back in.
       editor.setText(lines.getText(Line::LinePart::TabbedChars ));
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

    // Tabs are represented internally as a set of spaces
    // whose size is position dependent with special flags.
    // A flags value of 0x01 indicates the start of a tab
    // and a value of 0x02 indicates a filler space. you can
    // insert tabs by reading from source code which calls
    // the convertion function automatically as simulated below.

    insertText("\t");
    std::string flags = std::string(tabSize, std::to_underlying(Line::TabCommentDirectiveValues::TabFiller));
    flags[0] -= 1;
    TEST_ASSERT(lines.getText(Line::LinePart::Flags) == flags);

    // Tabs can be converted back to a single tab characters
    // which is useful for saving to source code files.
    std::string tabs = lines.replaceSpacesWithTabs(0);
    TEST_ASSERT(tabs == "\t");

    // There is also a line part that returns the single tab
    // character

    std::string tabbedChars = lines.getText(Line::LinePart::TabbedChars);
    TEST_ASSERT(tabbedChars == "\t");

    // The internal representation behaves like a tab character
    // when navigating with the cursor

    editor.setCursorPosition({0, 0});
    editor.moveRight();
    TEST_ASSERT(editor.getCursorPosition().getColumn() == tabSize);
    editor.moveLeft();
    TEST_ASSERT(editor.getCursorPosition().getColumn() == 0);

    // inserting characters before the tab makes it become shorter
    editor.setCursorPosition({0, 0});
    insertCharacter('a');
    updateEditor();
    TEST_ASSERT(lines.getText().size() == 3);
    // the tab is now only 2 spaces long. Deleting the character
    // makes it become longer again.
    editor.backspace();
    updateEditor();
    TEST_ASSERT(lines.getText().size() == 3);

    // to test deleting we need to insert a character before the tab
    // to avoid using smart auto indent.
    editor.setCursorPosition({0, 0});
    insertCharacter('a');
    updateEditor();
    editor.moveEnd();
    editor.backspace();
    updateEditor();
    TEST_ASSERT(lines.getText().size() == 1);

    editor.reset();

    //The last behavior to test is find/replace using
    // regular expressions.

    insertText("a\t");
    auto handler = editor.getFindReplaceHandler();
    handler->setFindRegEx(true);
    handler->setFindWord("\t");
    handler->findAllMatches();
    auto matches = handler->getMatches();
    TEST_ASSERT(matches.size() == 1);
    auto match =  matches[0];
    TEST_ASSERT(match.byteIndex == 1);
    TEST_ASSERT(match.length == 1);

    // Changing the size of the tab now changes
    // the indentation of the whole file.

    insertText("[[");
    insertCharacter('\n');
    TEST_ASSERT(lines.getLeadingLineSpaces(1) == 2 * tabSize);
    editor.setTabSize(5);
    TEST_ASSERT(lines.getLeadingLineSpaces(1) == 2 * 5);

    // To convert tabs to spaces you just make all the
    // flags 0x00 and to restore tabs set them back to
    // 0x01 and 0x02. This makes the conversion extremely
    // fast.

    editor.useSpacesForIndentation();
    TEST_ASSERT(lines.getLeadingLineSpaces(1) == 2 * 5);
    editor.setCursorPosition({1, 0});
    editor.moveRight();
    TEST_ASSERT(editor.getCursorPosition().getColumn() == 1);


    TEST_SUCCESS();
};