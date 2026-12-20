 #pragma once

#include <hex/ui/view.hpp>
#include <hex/providers/provider.hpp>
#include <hex/providers/provider_data.hpp>
#include <hex/providers/file_backed_provider_data.hpp>
#include <hex/helpers/fs.hpp>

#include <pl/pattern_language.hpp>
#include <pl/core/errors/error.hpp>

#include <hex/api/content_registry/settings.hpp>
#include <ui/text_editor.hpp>
#include <content/text_highlighting/pattern_language.hpp>
#include <hex/helpers/magic.hpp>
#include <ui/pattern_drawer.hpp>

 namespace pl::ptrn { class Pattern; }

namespace hex::plugin::builtin {

    class PatternSourceCode {
    public:
        explicit PatternSourceCode(std::function<void(prv::Provider *)> open = {});

        const std::string& get(prv::Provider *provider) const;
        void set(prv::Provider *provider, std::string source);
        [[nodiscard]] bool bind(prv::Provider *provider, const std::fs::path &path);
        void unbind(prv::Provider *provider);
        [[nodiscard]] std::optional<std::fs::path> getBinding(prv::Provider *provider) const;
        [[nodiscard]] bool flush(prv::Provider *provider);
        [[nodiscard]] bool hasPendingData(prv::Provider *provider) const;
        void setChangedCallback(std::function<void(prv::Provider *)> callback);
        [[nodiscard]] bool hasProviderSpecificSource(prv::Provider *provider) const;
        void setTabSize(i32 value);
        i32 getTabSize() const { return m_tabSize; }

    private:
        FileBackedProviderData<std::string> m_perProviderSource;
        u32 m_tabSize = 4;
    };

    using IdentifierHighlighter = hex::plugin::builtin::IdentifierHighlighter;
    class ViewPatternEditor : public View::Window {
    public:
        ViewPatternEditor();
        ~ViewPatternEditor() override;

        void drawAlwaysVisibleContent() override;
        std::unique_ptr<pl::PatternLanguage> *getPatternLanguage() { return &m_editorRuntime; }
        ui::TextEditor *getTextEditor();
        void incrementRunningHighlighters( i32 amount) { m_runningHighlighters += amount; }
        void setChangesWereColored(bool changesWereColored) { m_changesWereColored = changesWereColored; }
        void drawContent() override;
        enum class DangerousFunctionPerms : u8 { Ask, Allow, Deny };

        void drawHelpText() override;
        bool interrupted() const { return m_interrupt;}
        void resetInterrupt() { m_interrupt = false;}
        void interrupt() { m_interrupt = true; }

    private:
        class PopupAcceptPattern;

        struct PatternVariable {
            bool inVariable;
            bool outVariable;

            pl::core::Token::ValueType type;
            std::optional<pl::core::Token::Literal> value;
            std::vector<std::string> cases;
        };

        enum class EnvVarType : u8
        {
            Integer,
            Float,
            String,
            Bool
        };

        struct EnvVar {
            u64 id;
            std::string name;
            pl::core::Token::Literal value;
            EnvVarType type;

            bool operator==(const EnvVar &other) const {
                return this->id == other.id;
            }
        };

        struct AccessData {
            float progress;
            u32 color;
        };

        std::unique_ptr<pl::PatternLanguage> m_editorRuntime;

        std::mutex m_possiblePatternFilesMutex;
        PerProvider<std::vector<magic::FoundPattern>> m_possiblePatternFiles;
        bool m_runAutomatically   = false;
        PerProvider<bool> m_showConsole;
        bool m_triggerEvaluation  = false;
        std::atomic<bool> m_triggerAutoEvaluate = false;

        std::atomic<bool> m_lastEvaluationProcessed = true;
        std::atomic<int> m_lastEvaluationResult    = 0;

        std::atomic<u32> m_runningEvaluators = 0;
        std::atomic<u32> m_runningParsers    = 0;
        std::atomic<u32> m_runningHighlighters = 0;

        PerProvider<bool> m_patternInitialized;
        PerProvider<bool> m_hasUnparsedChanges;
        std::atomic<bool> m_changesWereColored = false;
        std::atomic<bool> m_allStepsCompleted = false;
        std::atomic<bool> m_interrupt;

        std::chrono::time_point<std::chrono::steady_clock> m_lastEditorChangeTime;

        PerProvider<ui::TextEditor> m_textEditor, m_consoleEditor;
        PerProvider<IdentifierHighlighter> m_identifierHighlighter;
        std::atomic<bool> m_consoleNeedsUpdate = false;

        std::atomic<bool> m_dangerousFunctionCalled = false;
        std::atomic<DangerousFunctionPerms> m_dangerousFunctionsAllowed = DangerousFunctionPerms::Ask;

        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.general", "hex.builtin.setting.general.suggest_patterns"> m_suggestSupportedPatterns = true;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.general", "hex.builtin.setting.general.search_patterns_online"> m_searchPatternsOnline = true;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.general", "hex.builtin.setting.general.auto_apply_patterns"> m_autoApplyPatterns = false;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.show_white_spaces"> m_showWhiteSpaces = false;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.disable_folds"> m_codeFoldsDisabled = false;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.syntactic_highlighting"> m_colorizeSyntax = true;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.semantic_highlighting"> m_colorizeIdentifiers = true;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.auto_indent"> m_autoIndent = true;
        ContentRegistry::Settings::SettingsVariable<int, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.tab_size"> m_tabSize = 4;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.auto_complete_delimiters"> m_autocompleteDelimiters = true;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.use_spaces_for_tabs"> m_useSpacesForTabs = true;
        ContentRegistry::Settings::SettingsVariable<int, "hex.builtin.setting.pattern_editor", "hex.builtin.setting.pattern_editor.find_count_limit"> m_maxFindCount = 9999;

        PerProvider<ui::VisualizerDrawer> m_visualizerDrawer;
        bool m_tooltipJustOpened = false;

        PatternSourceCode m_sourceCode;
        PerProvider<std::vector<std::string>> m_console;
        PerProvider<bool> m_executionDone;

        std::mutex m_logMutex;

        PerProvider<ImVec2> m_scroll;
        PerProvider<ImVec2> m_consoleScroll;
        PerProvider<std::optional<pl::core::err::PatternLanguageError>> m_lastEvaluationError;
        PerProvider<std::vector<pl::core::err::CompileError>> m_lastCompileError;
        PerProvider<const std::vector<pl::core::Evaluator::StackTrace>*> m_callStack;
        PerProvider<std::map<std::string, pl::core::Token::Literal>> m_lastEvaluationOutVars;
        PerProvider<std::map<std::string, PatternVariable>> m_patternVariables;


        PerProvider<std::list<EnvVar>> m_envVarEntries;

        TaskHolder m_analysisTask, m_parsingTask;
        PerProvider<bool> m_shouldAnalyze;
        PerProvider<bool> m_breakpointHit;
        PerProvider<bool> m_debuggerActive;
        PerProvider<std::unique_ptr<ui::PatternDrawer>> m_debuggerDrawer;
        std::atomic<bool> m_resetDebuggerVariables;
        int m_debuggerScopeIndex = 0;

        std::array<AccessData, 512> m_accessHistory = {};
        u32 m_accessHistoryIndex = 0;
        ContentRegistry::Settings::SettingsVariable<bool, "hex.builtin.setting.hex_editor", "hex.builtin.setting.hex_editor.pattern_parent_highlighting"> m_parentHighlightingEnabled = false;        bool m_replaceMode = false;
        bool m_openFindReplacePopUp = false;
        bool m_openGotoLinePopUp = false;
        std::map<std::fs::path, std::string> m_patternNames;
        std::mutex m_patternNamesMutex;

        ImRect m_textEditorHoverBox;
        ImRect m_consoleHoverBox;
        std::string m_focusedSubWindowName;
        float m_popupWindowHeight = 0;
        float m_popupWindowHeightChange = 0;
        bool m_findReplacePopupIsClosed = true;
        bool m_gotoPopupIsClosed = true;

        static inline std::array<std::string,256> m_findHistory;
        static inline u32 m_findHistorySize = 0;
        static inline u32 m_findHistoryIndex = 0;
        static inline std::array<std::string,256> m_replaceHistory;
        static inline u32 m_replaceHistorySize = 0;
        static inline u32 m_replaceHistoryIndex = 0;

    private:
        void drawConsole(ImVec2 size);
        void drawDebugger(ImVec2 size);

        void drawPatternSettings();
        void drawEnvVars(std::list<EnvVar> &envVars);
        void drawVariableSettings(std::map<std::string, PatternVariable> &patternVariables);

        void drawPatternTooltip(pl::ptrn::Pattern *pattern);

        void drawTextEditorFindReplacePopup(ui::TextEditor *textEditor);
        void drawTextEditorGotoLinePopup(ui::TextEditor *textEditor);

        void historyInsert(std::array<std::string, 256> &history, u32 &size, u32 &index, const std::string &value);

        bool loadPatternFile(const std::fs::path &path, prv::Provider *provider, bool trackFile = false);
        bool isPatternDirty(prv::Provider *provider) const { return m_sourceCode.hasPendingData(provider); }

        void parsePattern(const std::string &code, const std::fs::path &path, prv::Provider *provider);
        void evaluatePattern(const std::string &code, prv::Provider *provider);

        ui::TextEditor *getEditorFromFocusedWindow();
        void setupFindReplace(ui::TextEditor *editor);
        void setupGotoLine(ui::TextEditor *editor);

        void registerEvents();
        void registerMenuItems();
        void registerHandlers();

        /**
         * @brief Reads the description of each pattern file in background tasks, one for each hardware thread
         * @param paths The pattern files. A file that already has a name is skipped.
         */
        void readPatternNames(const std::vector<std::fs::path> &paths);
        void openPatternFile(bool trackFile);
        void savePatternToCurrentFile(bool trackFile);
        void savePatternAsNewFile(bool trackFile);

        void appendEditorText(const std::string &text);
        void appendVariable(const std::string &type);
        void appendArray(const std::string &type, size_t size);
        bool areShortcutKeysPressed(const Shortcut &shortcut);
    };

}
