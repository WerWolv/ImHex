#include <hex/test/tests.hpp>

#include <ui/text_editor.hpp>
#include <content/views/view_pattern_editor.hpp>

using TextEditor = hex::ui::TextEditor;

TEST_SEQUENCE("TypingAClosingCharacterStepsOverIt") {
    TextEditor editor;
    auto &lines = editor.getLines();
    editor.setLanguageDefinition(TextEditor::LanguageDefinition::PatternLanguage());

    auto type = [&](const std::string &text) {
        for (char c : text) {
            lines.insertCharacter(c);
            lines.setFlags(true);
            lines.updateLineInfo();
        }
    };

    for (const auto &[open, close] : { std::pair{ '(', ')' }, std::pair{ '[', ']' }, std::pair{ '{', '}' }, std::pair{ '<', '>' } }) {
        editor.reset();
        editor.setText("u8 a");
        lines.moveEnd();

        type(std::string{ open });
        TEST_ASSERT(editor.getText().starts_with(std::string("u8 a") + open + close), "text after '{}': {}", open, editor.getText());
        TEST_ASSERT(editor.getCursorPosition().getColumn() == 5, "column after '{}': {}", open, editor.getCursorPosition().getColumn());

        type(std::string{ close });
        TEST_ASSERT(editor.getText().starts_with(std::string("u8 a") + open + close), "text after '{}': {}", close, editor.getText());
        TEST_ASSERT(!editor.getText().starts_with(std::string("u8 a") + open + close + close), "doubled '{}': {}", close, editor.getText());
        TEST_ASSERT(editor.getCursorPosition().getColumn() == 6, "column after '{}': {}", close, editor.getCursorPosition().getColumn());

        // The next character goes after the closing one, not before it.
        type(";");
        TEST_ASSERT(editor.getText().starts_with(std::string("u8 a") + open + close + ";"), "text after ';': {}", editor.getText());
    }

    TEST_SUCCESS();
};
