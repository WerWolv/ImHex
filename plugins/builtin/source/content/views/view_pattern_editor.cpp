#include "content/views/view_pattern_editor.hpp"
#include <hex/api/project_manager.hpp>

#include <fonts/blender_icons.hpp>
#include <fonts/tabler_icons.hpp>

#include <hex/api/achievement_manager.hpp>
#include <hex/api/http/store_api.hpp>
#include <hex/api/content_registry/user_interface.hpp>
#include <hex/api/content_registry/file_type_handler.hpp>
#include <hex/api/content_registry/settings.hpp>
#include <hex/api/content_registry/views.hpp>
#include <hex/api/content_registry/reports.hpp>
#include <hex/api/content_registry/pattern_language.hpp>

#include <hex/api/events/events_provider.hpp>
#include <hex/api/events/events_interaction.hpp>
#include <hex/api/events/requests_interaction.hpp>

#include <pl/patterns/pattern.hpp>
#include <pl/core/ast/ast_node_variable_decl.hpp>
#include <pl/core/ast/ast_node_builtin_type.hpp>
#include <pl/core/ast/ast_node_enum.hpp>


#include <hex/helpers/fs.hpp>
#include <hex/helpers/utils.hpp>
#include <hex/helpers/magic.hpp>
#include <hex/helpers/default_paths.hpp>
#include <hex/helpers/file_attached_data.hpp>


#include <popups/popup_question.hpp>
#include <popups/popup_file_chooser.hpp>
#include <toasts/toast_notification.hpp>

#include <chrono>
#include <ranges>
#include <thread>

#include <wolv/io/file.hpp>
#include <wolv/io/fs.hpp>
#include <wolv/utils/charconv.hpp>
#include <wolv/utils/guards.hpp>
#include <wolv/utils/lock.hpp>

#include <romfs/romfs.hpp>

#include <fonts/fonts.hpp>
#include <hex/api/content_registry/communication_interface.hpp>
#include <hex/api/events/requests_gui.hpp>
#include <hex/helpers/menu_items.hpp>
#include <hex/helpers/logger.hpp>
#include <hex/helpers/formatting.hpp>
#include <hex/helpers/unicode.hpp>
#include <content/text_highlighting/pattern_language.hpp>


extern ImGuiKey ImGui_ImplGlfw_KeyToImGuiKey(int keycode, int scancode);

// Specialization for std::chrono::duration<double>
template <>
struct fmt::formatter<std::chrono::duration<double>> {
    constexpr auto parse(fmt::format_parse_context& ctx) -> decltype(ctx.begin()) {
        return ctx.end();
    }

    template <typename FormatContext>
    auto format(const std::chrono::duration<double>& duration, FormatContext& ctx) const {
        return fmt::format_to(ctx.out(), "{} seconds", duration.count());
    }
};

namespace hex::plugin::builtin {

    using namespace hex::literals;

    constexpr static auto TextEditorView    = "/##pattern_editor_";
    constexpr static auto ConsoleView       = "/##console_";

    hex::Key imGuiKeyToKey(ImGuiKey key)
    {
        switch (key)
        {
            case ImGuiKey_Tab:              return Keys::Tab;
            case ImGuiKey_LeftArrow:        return Keys::Left;
            case ImGuiKey_RightArrow:       return Keys::Right;
            case ImGuiKey_UpArrow:          return Keys::Up;
            case ImGuiKey_DownArrow:        return Keys::Down;
            case ImGuiKey_PageUp:           return Keys::PageUp;
            case ImGuiKey_PageDown:         return Keys::PageDown;
            case ImGuiKey_Home:             return Keys::Home;
            case ImGuiKey_End:              return Keys::End;
            case ImGuiKey_Insert:           return Keys::Insert;
            case ImGuiKey_Delete:           return Keys::Delete;
            case ImGuiKey_Backspace:        return Keys::Backspace;
            case ImGuiKey_Space:            return Keys::Space;
            case ImGuiKey_Enter:            return Keys::Enter;
            case ImGuiKey_Escape:           return Keys::Escape;
            case ImGuiKey_Apostrophe:       return Keys::Apostrophe;
            case ImGuiKey_Comma:            return Keys::Comma;
            case ImGuiKey_Minus:            return Keys::Minus;
            case ImGuiKey_Period:           return Keys::Period;
            case ImGuiKey_Slash:            return Keys::Slash;
            case ImGuiKey_Semicolon:        return Keys::Semicolon;
            case ImGuiKey_Equal:            return Keys::Equals;
            case ImGuiKey_LeftBracket:      return Keys::LeftBracket;
            case ImGuiKey_Backslash:        return Keys::Backslash;
            case ImGuiKey_Oem102:           return Keys::World1;
            case ImGuiKey_RightBracket:     return Keys::RightBracket;
            case ImGuiKey_GraveAccent:      return Keys::GraveAccent;
            case ImGuiKey_CapsLock:         return Keys::CapsLock;
            case ImGuiKey_ScrollLock:       return Keys::ScrollLock;
            case ImGuiKey_NumLock:          return Keys::NumLock;
            case ImGuiKey_PrintScreen:      return Keys::PrintScreen;
            case ImGuiKey_Pause:            return Keys::Pause;
            case ImGuiKey_Keypad0:          return Keys::KeyPad0;
            case ImGuiKey_Keypad1:          return Keys::KeyPad1;
            case ImGuiKey_Keypad2:          return Keys::KeyPad2;
            case ImGuiKey_Keypad3:          return Keys::KeyPad3;
            case ImGuiKey_Keypad4:          return Keys::KeyPad4;
            case ImGuiKey_Keypad5:          return Keys::KeyPad5;
            case ImGuiKey_Keypad6:          return Keys::KeyPad6;
            case ImGuiKey_Keypad7:          return Keys::KeyPad7;
            case ImGuiKey_Keypad8:          return Keys::KeyPad8;
            case ImGuiKey_Keypad9:          return Keys::KeyPad9;
            case ImGuiKey_KeypadDecimal:    return Keys::KeyPadDecimal;
            case ImGuiKey_KeypadDivide:     return Keys::KeyPadDivide;
            case ImGuiKey_KeypadMultiply:   return Keys::KeyPadMultiply;
            case ImGuiKey_KeypadSubtract:   return Keys::KeyPadSubtract;
            case ImGuiKey_KeypadAdd:        return Keys::KeyPadAdd;
            case ImGuiKey_KeypadEnter:      return Keys::KeyPadEnter;
            case ImGuiKey_KeypadEqual:      return Keys::KeyPadEqual;
            case ImGuiKey_RightShift:
            case ImGuiKey_LeftShift:        return static_cast<Keys>(hex::SHIFT.getKeyCode());
            case ImGuiKey_RightCtrl:
            case ImGuiKey_LeftCtrl:         return static_cast<Keys>(hex::CTRLCMD.getKeyCode());
            case ImGuiKey_RightAlt:
            case ImGuiKey_LeftAlt:          return static_cast<Keys>(hex::ALT.getKeyCode());
            case ImGuiKey_RightSuper:
            case ImGuiKey_LeftSuper:        return static_cast<Keys>(hex::SUPER.getKeyCode());
            case ImGuiKey_Menu:             return Keys::Menu;
            case ImGuiKey_0:                return Keys::Num0;
            case ImGuiKey_1:                return Keys::Num1;
            case ImGuiKey_2:                return Keys::Num2;
            case ImGuiKey_3:                return Keys::Num3;
            case ImGuiKey_4:                return Keys::Num4;
            case ImGuiKey_5:                return Keys::Num5;
            case ImGuiKey_6:                return Keys::Num6;
            case ImGuiKey_7:                return Keys::Num7;
            case ImGuiKey_8:                return Keys::Num8;
            case ImGuiKey_9:                return Keys::Num9;
            case ImGuiKey_A:                return Keys::A;
            case ImGuiKey_B:                return Keys::B;
            case ImGuiKey_C:                return Keys::C;
            case ImGuiKey_D:                return Keys::D;
            case ImGuiKey_E:                return Keys::E;
            case ImGuiKey_F:                return Keys::F;
            case ImGuiKey_G:                return Keys::G;
            case ImGuiKey_H:                return Keys::H;
            case ImGuiKey_I:                return Keys::I;
            case ImGuiKey_J:                return Keys::J;
            case ImGuiKey_K:                return Keys::K;
            case ImGuiKey_L:                return Keys::L;
            case ImGuiKey_M:                return Keys::M;
            case ImGuiKey_N:                return Keys::N;
            case ImGuiKey_O:                return Keys::O;
            case ImGuiKey_P:                return Keys::P;
            case ImGuiKey_Q:                return Keys::Q;
            case ImGuiKey_R:                return Keys::R;
            case ImGuiKey_S:                return Keys::S;
            case ImGuiKey_T:                return Keys::T;
            case ImGuiKey_U:                return Keys::U;
            case ImGuiKey_V:                return Keys::V;
            case ImGuiKey_W:                return Keys::W;
            case ImGuiKey_X:                return Keys::X;
            case ImGuiKey_Y:                return Keys::Y;
            case ImGuiKey_Z:                return Keys::Z;
            case ImGuiKey_F1:               return Keys::F1;
            case ImGuiKey_F2:               return Keys::F2;
            case ImGuiKey_F3:               return Keys::F3;
            case ImGuiKey_F4:               return Keys::F4;
            case ImGuiKey_F5:               return Keys::F5;
            case ImGuiKey_F6:               return Keys::F6;
            case ImGuiKey_F7:               return Keys::F7;
            case ImGuiKey_F8:               return Keys::F8;
            case ImGuiKey_F9:               return Keys::F9;
            case ImGuiKey_F10:              return Keys::F10;
            case ImGuiKey_F11:              return Keys::F11;
            case ImGuiKey_F12:              return Keys::F12;
            case ImGuiKey_F13:              return Keys::F13;
            case ImGuiKey_F14:              return Keys::F14;
            case ImGuiKey_F15:              return Keys::F15;
            case ImGuiKey_F16:              return Keys::F16;
            case ImGuiKey_F17:              return Keys::F17;
            case ImGuiKey_F18:              return Keys::F18;
            case ImGuiKey_F19:              return Keys::F19;
            case ImGuiKey_F20:              return Keys::F20;
            case ImGuiKey_F21:              return Keys::F21;
            case ImGuiKey_F22:              return Keys::F22;
            case ImGuiKey_F23:              return Keys::F23;
            case ImGuiKey_F24:              return Keys::F24;
            default:                        return Keys::Invalid;
        }
    }

    u32 checkKeysInRange(ImGuiKey start_key, ImGuiKey stop_key) {
        u32 downKeys = 0;
        for (ImGuiKey imGuiKey = start_key; imGuiKey <= stop_key; imGuiKey = (ImGuiKey)(imGuiKey + 1)) {
            if (!ImGui::IsKeyDown(imGuiKey))
                continue;

            downKeys |= imGuiKeyToKey(imGuiKey).getKeyCode();
        }
        return downKeys;
    }

    bool ViewPatternEditor::areShortcutKeysPressed(const Shortcut &shortcut) {
        if (shortcut == Shortcut::None)
            return false;

        ImGuiKey keyToCheck = ImGuiKey_None;
        u32 shortcutKeys = 0;
        for (const auto &key : shortcut.getKeys()) {
            if (key == AllowWhileTyping || key == CurrentView || key  == ShowOnWelcomeScreen)
                continue;
            if (key != SHIFT && key != CTRLCMD && key != ALT && key != SUPER)
                keyToCheck = ImGui_ImplGlfw_KeyToImGuiKey(keyToScanCode(static_cast<Keys>(key.getKeyCode())), -1);
            shortcutKeys |= key.getKeyCode();
        }

        if (keyToCheck == ImGuiKey_None || !ImGui::IsKeyPressed(keyToCheck))
            return false;

        u32 pressedKeys = imGuiKeyToKey(keyToCheck).getKeyCode();
        pressedKeys |= checkKeysInRange(ImGuiKey_LeftCtrl, ImGuiKey_RightSuper);

        if (pressedKeys == 0)
            return false;

        log::debug("Pressed keys, Shortcut keys : {:#X},{:#X} ", pressedKeys, shortcutKeys);
        return pressedKeys == shortcutKeys;
    }

    class ViewPatternEditor::PopupAcceptPattern : public Popup<PopupAcceptPattern> {
    public:
        explicit PopupAcceptPattern(ViewPatternEditor *view) : Popup("hex.builtin.view.pattern_editor.accept_pattern"_unlocalized, ICON_VS_SYMBOL_NAMESPACE), m_view(view) {}

        void drawContent() override {
            std::scoped_lock lock(m_view->m_possiblePatternFilesMutex);

            auto* provider = ImHexApi::Provider::get();
            if (provider == nullptr) {
                this->close();
                return;
            }

            if (m_view->m_sourceCode.hasProviderSpecificSource(provider)) {
                this->close();
                return;
            }

            if (m_download.valid()) {
                if (m_download.wait_for(std::chrono::seconds(0ll)) != std::future_status::ready) {
                    ImGuiExt::TextSpinner("hex.ui.common.loading"_lang);
                    return;
                }

                const auto result = m_download.get();
                if (result.isSuccess()) {
                    m_view->loadPatternFile(result.getPath(), provider, false);
                } else {
                    log::error("Failed to download suggested pattern: {}", result.getErrorMessage());
                    ui::ToastError::open("hex.builtin.view.store.download_error"_lang);
                }

                this->close();
                return;
            }

            const auto &possiblePatterns = m_view->m_possiblePatternFiles.get(provider);
            if (possiblePatterns.empty()) {
                this->close();
                return;
            }
            m_selectedPatternFile = std::min<u32>(m_selectedPatternFile, possiblePatterns.size() - 1);

            ImGuiExt::TextFormattedWrapped("{}", static_cast<const char *>("hex.builtin.view.pattern_editor.accept_pattern.desc"_lang));

            if (ImGui::BeginTable("##patterns_accept", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter, scaled(400, 200))) {
                u32 index = 0;
                for (const auto &[path, author, description, matcher, downloadUrl, remote] : possiblePatterns) {
                    ImGui::PushID(index + 1);
                    ImGui::TableNextRow();

                    auto fileName = wolv::util::toUTF8String(path.filename());

                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(remote ? ICON_TA_WORLD : "  ");

                    ImGui::TableNextColumn();
                    if (ImGui::Selectable(!description.empty() ? description.c_str() : fileName.c_str(), index == m_selectedPatternFile, ImGuiSelectableFlags_NoAutoClosePopups | ImGuiSelectableFlags_SpanAllColumns))
                        m_selectedPatternFile = index;
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_Stationary | ImGuiHoveredFlags_DelayNormal)) {
                        if (ImGui::BeginTooltip()) {
                            ImGui::TextUnformatted(fileName.c_str());

                            if (!author.empty()) {
                                ImGui::SameLine();
                                ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                                ImGui::SameLine();
                                ImGui::TextUnformatted(author.c_str());
                            }

                            if (!description.empty()) {
                                ImGui::Separator();
                                ImGui::TextUnformatted(description.c_str());
                            }

                            ImGui::EndTooltip();
                        }
                    }

                    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
                        this->applyPattern(possiblePatterns[m_selectedPatternFile], provider);

                    ImGuiExt::InfoTooltip(wolv::util::toUTF8String(path).c_str());

                    ImGui::TableNextColumn();
                    if (!description.empty())
                        ImGuiExt::TextFormatted("({})", fileName);

                    index++;

                    ImGui::PopID();
                }

                ImGui::EndTable();
            }

            ImGui::NewLine();
            ImGuiExt::TextFormattedCenteredHorizontal("{}", "hex.builtin.view.pattern_editor.accept_pattern.question"_lang);
            ImGui::NewLine();

            const auto &selectedPattern = possiblePatterns[m_selectedPatternFile];
            ImGuiExt::ConfirmButtons("hex.ui.common.yes"_lang, "hex.ui.common.no"_lang,
                [this, provider, selectedPattern] {
                    this->applyPattern(selectedPattern, provider);
                },
                [this] {
                    this->close();
                }
            );

            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                this->close();
        }

        [[nodiscard]] ImGuiWindowFlags getFlags() const override {
            return ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize;
        }

    private:
        void applyPattern(const magic::FoundPattern &pattern, prv::Provider *provider) {
            if (pattern.remote) {
                m_download = StoreApi::download(
                    &paths::Patterns,
                    wolv::util::toUTF8String(pattern.patternFilePath.filename()),
                    pattern.downloadUrl
                );
            } else {
                m_view->loadPatternFile(pattern.patternFilePath, provider, false);
                this->close();
            }
        }

        ViewPatternEditor *m_view;
        StoreApi::DownloadRequest m_download;
        u32 m_selectedPatternFile = 0;
    };


    PatternSourceCode::PatternSourceCode(std::function<void(prv::Provider *)> open)
        : m_perProviderSource({
              .typeId = "hex.builtin.pattern-source",
              .displayName = "hex.builtin.view.pattern_editor.name"_unlocalized,
              .displayIcon = ICON_VS_FILE_CODE,
              .extensions = { { "Pattern File", "hexpat" }, { "Pattern Import File", "pat" } },
              .encode = [this](const std::string &source) {
                  // do this here so it's not called every .get() and .set()
                  const auto formattedSource = formatPattern(source, m_tabSize);
                  return FileBackedProviderData<std::string>::SerializedData(formattedSource.begin(), formattedSource.end());
              },
              .decode = [](std::span<const u8> data) -> std::optional<std::string> {
                  // do this here so it's not called every .get() and .set()
                  return std::string(data.begin(), data.end());
              },
              .open = std::move(open),
              .import = [](const std::fs::path &path) {
                  wolv::io::File file(path, wolv::io::File::Mode::Read);
                  if (!file.isValid())
                      return false;
                  auto code = file.readString();
                  if (!code.starts_with("//+-#:"))
                      return true;
                  const auto newline = code.find('\n');
                  const auto states = code.substr(6, newline == std::string::npos ? std::string::npos : newline - 6);
                  code.erase(0, newline == std::string::npos ? code.size() : newline + 1);
                  file.close();
                  if (!hex::impl::writeFileAtomically(path, std::span(reinterpret_cast<const u8 *>(code.data()), code.size())))
                      return false;
                  if (!states.empty()) {
                      FileAttachedData<"closed_folds", std::string> folds;
                      folds.get(path) = states;
                  }
                  return true;
              }
          }) {}

    const std::string& PatternSourceCode::get(prv::Provider* provider) const {
        return m_perProviderSource.get(provider);
    }

    void PatternSourceCode::set(prv::Provider *provider, std::string source) {
        if (m_perProviderSource.get(provider) != source)
            m_perProviderSource.set(std::move(source), provider);
    }

    bool PatternSourceCode::bind(prv::Provider *provider, const std::fs::path &path) {
        return m_perProviderSource.bind(provider, path);
    }

    void PatternSourceCode::unbind(prv::Provider *provider) {
        m_perProviderSource.unbind(provider);
    }

    std::optional<std::fs::path> PatternSourceCode::getBinding(prv::Provider *provider) const {
        return m_perProviderSource.getBinding(provider);
    }

    bool PatternSourceCode::flush(prv::Provider *provider) {
        return m_perProviderSource.flush(provider);
    }

    bool PatternSourceCode::hasPendingData(prv::Provider *provider) const {
        return m_perProviderSource.hasPendingData(provider);
    }

    void PatternSourceCode::setChangedCallback(std::function<void(prv::Provider *)> callback) {
        m_perProviderSource.setChangedCallback(std::move(callback));
    }

    bool PatternSourceCode::hasProviderSpecificSource(prv::Provider* provider) const {
        return !m_perProviderSource.get(provider).empty();
    }

    void PatternSourceCode::setTabSize(i32 value) {
        m_tabSize = std::max(0, std::min(32, value));
    }

    ViewPatternEditor::ViewPatternEditor()
        : View::Window("hex.builtin.view.pattern_editor.name"_unlocalized, ICON_VS_SYMBOL_NAMESPACE),
          m_sourceCode([this](prv::Provider *) { this->bringToFront(); }) {
        m_editorRuntime = std::make_unique<pl::PatternLanguage>();
        ContentRegistry::PatternLanguage::configureRuntime(*m_editorRuntime, nullptr);

        m_sourceCode.setChangedCallback([this](prv::Provider *provider) {
            auto sourceCode = m_sourceCode.get(provider);
            auto &editor = m_textEditor.get(provider);
            std::string path;
            if (m_sourceCode.getBinding(provider).has_value()) {
                path = m_sourceCode.getBinding(provider)->generic_string();
                editor.setPath(path);
            }
            if (editor.getText() == sourceCode)
                return;
            editor.setText(sourceCode);
            editor.setTextChanged(false);
            m_hasUnparsedChanges.get(provider) = true;
            m_patternInitialized.get(provider) = false;
            if (!path.empty()) {
                if (editor.getLines().getLanguageDefinition().m_tokenize == nullptr)
                    editor.setLanguageDefinition(ui::TextEditor::LanguageDefinition::PatternLanguage());
            }
        });

        registerEvents();
        registerMenuItems();
        registerHandlers();

        // Initialize the text editor with some basic help text
        m_textEditor.setOnCreateCallback([this](auto *provider, ui::TextEditor &editor) {
            if (editor.getLines().getLanguageDefinition().m_tokenize == nullptr)
                editor.setLanguageDefinition(ui::TextEditor::LanguageDefinition::PatternLanguage());
            if (ImHexApi::Provider::getProviders().size() > 1)
                return;
            if (!m_sourceCode.get(provider).empty())
                return;

            std::string text = "hex.builtin.view.pattern_editor.default_help_text"_lang;
            text = "// " + wolv::util::replaceStrings(text, "\n", "\n// ");

            editor.setText(text);
            editor.setTextChanged(false);
        });

        m_consoleEditor.setOnCreateCallback([](prv::Provider *, ui::TextEditor &editor) {
            if (editor.getLines().getLanguageDefinition().m_tokenize == nullptr) {
                editor.setLanguageDefinition(ui::TextEditor::LanguageDefinition::ConsoleLog());
                editor.setShowWhitespaces(false);
                editor.setReadOnly(true);
                editor.setShowCursor(false);
                editor.setShowLineNumbers(false);
                editor.getLines().enableCodeFolds(false);
                std::string error = "E: ";
                std::string arrow = "  -->   in ";
                editor.addClickableText(error);
                editor.addClickableText(error + arrow);
            }
        });
    }

    ViewPatternEditor::~ViewPatternEditor() {
        RequestPatternEditorSelectionChange::unsubscribe(this);
        RequestSetPatternLanguageCode::unsubscribe(this);
        RequestTriggerPatternEvaluation::unsubscribe(this);
        EventFileLoaded::unsubscribe(this);
        EventProviderChanged::unsubscribe(this);
        EventProviderClosed::unsubscribe(this);
        RequestAddVirtualFile::unsubscribe(this);
    }

    void ViewPatternEditor::setupFindReplace(ui::TextEditor *editor) {
        if (editor == nullptr)
            return;
        if (m_openFindReplacePopUp) {
            m_openFindReplacePopUp = false;
            auto style = ImGui::GetStyle();

            auto labelSize = ImGui::CalcTextSize(ICON_VS_WHOLE_WORD);

            // Six icon buttons
            auto popupSizeX =  (labelSize.x + style.FramePadding.x * 2.0F) * 6.0F;

            // 2 * 9 spacings in between elements
            popupSizeX += style.FramePadding.x * 18.0F;

            // Text input fields are set to 12 characters wide
            popupSizeX += ImGui::GetFontSize() * 12.0F;

            // IndexOfCount text
            popupSizeX +=  ImGui::CalcTextSize("2000 of 2000").x + 2.0F;
            popupSizeX += style.FramePadding.x * 2.0F;

            // Position of popup relative to parent window
            ImVec2 windowPosForPopup;
            windowPosForPopup.x = m_textEditorHoverBox.Max.x - style.ScrollbarSize - popupSizeX;

            if (m_focusedSubWindowName.contains(ConsoleView))
                windowPosForPopup.y = m_consoleHoverBox.Min.y;
            else if (m_focusedSubWindowName.contains(TextEditorView))
                windowPosForPopup.y = m_textEditorHoverBox.Min.y;
            else
                return;
            ImGui::SetNextWindowPos(windowPosForPopup);
            ImGui::OpenPopup("##text_editor_view_find_replace_popup");
        }
        drawTextEditorFindReplacePopup(editor);

    }

    void ViewPatternEditor::setupGotoLine(ui::TextEditor *editor) {

        // Context menu entries that open the goto line popup
        if (m_openGotoLinePopUp) {
            m_openGotoLinePopUp = false;
            // Place the popup at the top right of the window
            auto style = ImGui::GetStyle();


            auto labelSize = ImGui::CalcTextSize("hex.builtin.view.pattern_editor.goto_line"_lang);

            auto popupSizeX =  (labelSize.x + style.FramePadding.x * 2.0F);


            // Text input fields are set to 8 characters wide
            popupSizeX += ImGui::CalcTextSize("00000000").x;

            popupSizeX += style.WindowPadding.x * 2.0F;
            // Position of popup relative to parent window
            ImVec2 windowPosForPopup;


            // Move to the right so as not to overlap the scrollbar
            windowPosForPopup.x = m_textEditorHoverBox.Max.x - style.ScrollbarSize - popupSizeX;

            if (m_focusedSubWindowName.contains(ConsoleView)) {
                windowPosForPopup.y = m_consoleHoverBox.Min.y;
            } else if (m_focusedSubWindowName.contains(TextEditorView)) {
                windowPosForPopup.y = m_textEditorHoverBox.Min.y;
            } else {
                return;
            }

            ImGui::SetNextWindowPos(windowPosForPopup);
            ImGui::OpenPopup("##text_editor_view_goto_line_popup");

        }
        drawTextEditorGotoLinePopup(editor);
    }

    void ViewPatternEditor::drawPatternSettings() {
        const auto size = scaled(0, 150);

        if (ImGuiExt::BeginSubWindow("hex.builtin.view.pattern_editor.settings"_lang, nullptr, size)) {
            this->drawVariableSettings(*m_patternVariables);
        }
        ImGuiExt::EndSubWindow();

        ImGui::NewLine();

        if (ImGuiExt::BeginSubWindow("hex.builtin.view.pattern_editor.env_vars"_lang, nullptr, size)) {
            this->drawEnvVars(*m_envVarEntries);
        }
        ImGuiExt::EndSubWindow();
    }


    void ViewPatternEditor::drawContent() {
        auto provider = ImHexApi::Provider::get();

        if (ImHexApi::Provider::isValid() && provider->isAvailable()) {
            const ImGuiContext& g = *ImGui::GetCurrentContext();
            if (g.CurrentWindow->Appearing)
                return;

            auto *focusedSubWindow = getFocusedSubWindow();
            if (focusedSubWindow != nullptr)
                m_focusedSubWindowName = focusedSubWindow->Name;

            auto defaultEditorSize = ImGui::GetContentRegionAvail();
            defaultEditorSize.y *= 0.66F;

            fonts::CodeEditor().push();

            if (m_showConsole) {
                ImGui::SetNextWindowSizeConstraints(
                    ImVec2(
                        defaultEditorSize.x,
                        ImGui::GetTextLineHeightWithSpacing() * 2
                    ),
                    ImVec2(
                        defaultEditorSize.x,
                        std::min(
                            ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() * 4,
                            ImGui::GetContentRegionAvail().y * 0.8F
                        )
                    )
                );
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0F, 0.0F));
                if (ImGui::BeginChild("##pattern_editor_resizer", defaultEditorSize, ImGuiChildFlags_ResizeY)) {
                    m_textEditor.get(provider).render("##pattern_editor", ImGui::GetContentRegionAvail(), true);
                    m_textEditorHoverBox = ImGui::GetCurrentWindow()->Rect();
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
            } else {
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0F, 0.0F));
                if (ImGui::BeginChild("##pattern_editor_resizer", ImGui::GetContentRegionAvail() - ImVec2(0, ImGui::GetTextLineHeightWithSpacing() - ImGui::GetStyle().ChildBorderSize))) {
                    m_textEditor.get(provider).render("##pattern_editor", ImGui::GetContentRegionAvail(), true);
                    m_textEditorHoverBox = ImGui::GetCurrentWindow()->Rect();
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
            }
            fonts::CodeEditor().pop();

            m_consoleHoverBox = ImGui::GetCurrentWindow()->Rect();
            m_consoleHoverBox.Min.y = m_textEditorHoverBox.Max.y;

            if (m_textEditor.get(provider).raiseContextMenu())  {
                RequestOpenPopup::post("hex.builtin.menu.edit");
                m_textEditor.get(provider).clearRaiseContextMenu();

                if (!m_textEditor.get(provider).hasSelection())
                    m_textEditor.get(provider).getLines().selectWordUnderCursor();
            }

            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr) {
                setupFindReplace(editor);
                setupGotoLine(editor);
            }

            if (m_showConsole.get(provider)) {
                auto settingsSize = ImGui::GetContentRegionAvail();
                if (m_debuggerActive.get(provider)) {
                    settingsSize.y -= ImGui::GetTextLineHeightWithSpacing() * 2.5F;

                    if (ImGui::BeginTabBar("##settings")) {
                        const auto startY = ImGui::GetCursorPosY();

                        if (ImGui::BeginTabItem("hex.builtin.view.pattern_editor.console"_lang)) {
                            this->drawConsole(settingsSize);
                            ImGui::EndTabItem();
                        }
                        if (ImGui::BeginTabItem("hex.builtin.view.pattern_editor.debugger"_lang)) {
                            this->drawDebugger(settingsSize);
                            ImGui::EndTabItem();
                        }

                        ImGui::SetCursorPosY(startY + settingsSize.y + ImGui::GetStyle().ItemSpacing.y * 2);

                        ImGui::EndTabBar();
                    }
                } else {
                    settingsSize.y -= ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
                    this->drawConsole(settingsSize);
                }
            }

            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);

            {
                auto &runtime = ContentRegistry::PatternLanguage::getRuntime();
                if (runtime.isRunning()) {
                    if (m_breakpointHit) {
                        if (ImGuiExt::IconButton(ICON_VS_DEBUG_CONTINUE, ImGuiExt::GetCustomColorVec4(ImGuiCustomCol_ToolbarYellow)))
                            m_breakpointHit = false;
                        ImGui::SameLine();
                        if (ImGuiExt::IconButton(ICON_VS_DEBUG_STEP_INTO, ImGuiExt::GetCustomColorVec4(ImGuiCustomCol_ToolbarYellow))) {
                            runtime.getInternals().evaluator->pauseNextLine();
                            m_breakpointHit = false;
                        }
                    } else {
                        if (ImGuiExt::IconButton(ICON_VS_DEBUG_STOP, ImGuiExt::GetCustomColorVec4(ImGuiCustomCol_ToolbarRed)))
                            runtime.abort();
                    }
                } else {
                    if (ImGuiExt::IconButton(ICON_VS_DEBUG_START, ImGuiExt::GetCustomColorVec4(ImGuiCustomCol_ToolbarGreen)) || m_triggerEvaluation) {
                        m_triggerEvaluation = false;
                        this->evaluatePattern(m_textEditor.get(provider).getText(), provider);
                    }
                }


                ImGui::PopStyleVar();

                ImGui::SameLine();
                if (m_runningEvaluators > 0) {
                    if (m_breakpointHit) {
                        ImGuiExt::TextFormatted("hex.builtin.view.pattern_editor.breakpoint_hit"_lang, runtime.getInternals().evaluator->getPauseLine().value_or(0));
                    } else {
                        ImGuiExt::TextSpinner("hex.builtin.view.pattern_editor.evaluating"_lang);
                    }

                    ImGui::SameLine();
                    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                    ImGui::SameLine();

                    const auto padding = ImGui::GetStyle().FramePadding.y;

                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2());
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2());
                    if (ImGui::BeginChild("##read_cursor", ImGui::GetContentRegionAvail() + ImVec2(0, padding), true)) {
                        const auto startPos = ImGui::GetCursorScreenPos();
                        const auto size    = ImGui::GetContentRegionAvail();

                        const auto dataBaseAddress = runtime.getInternals().evaluator->getDataBaseAddress();
                        const auto dataSize = runtime.getInternals().evaluator->getDataSize();

                        const auto insertPos = [&, this](u64 address, u32 color) {
                            const auto progress = float(address - dataBaseAddress) / float(dataSize);

                            m_accessHistory[m_accessHistoryIndex] = { .progress=progress, .color=color };
                            m_accessHistoryIndex = (m_accessHistoryIndex + 1) % m_accessHistory.size();
                        };

                        insertPos(runtime.getLastReadAddress(),         ImGuiExt::GetCustomColorU32(ImGuiCustomCol_ToolbarBlue));
                        insertPos(runtime.getLastWriteAddress(),        ImGuiExt::GetCustomColorU32(ImGuiCustomCol_ToolbarRed));
                        insertPos(runtime.getLastPatternPlaceAddress(), ImGuiExt::GetCustomColorU32(ImGuiCustomCol_ToolbarGreen));

                        const auto drawList = ImGui::GetWindowDrawList();
                        for (const auto &[progress, color] : m_accessHistory) {
                            if (progress <= 0) continue;

                            const auto linePos = startPos + ImVec2(size.x * progress, 0);

                            drawList->AddLine(linePos, linePos + ImVec2(0, size.y), color, 2_scaled);
                        }
                    }
                    ImGui::EndChild();
                    ImGui::PopStyleVar(2);

                } else {
                    ImGui::SameLine(0, 10_scaled);
                    if (ImGuiExt::DimmedIconToggle(ICON_VS_EDIT_SPARKLE, &m_runAutomatically)) {
                        if (m_runAutomatically)
                            m_hasUnparsedChanges.get(provider) = true;
                    }
                    ImGui::SetItemTooltip("%s", "hex.builtin.view.pattern_editor.auto"_lang.get());

                    ImGui::SameLine(0, 5_scaled);

                    bool showConsole = m_showConsole.get(provider);
                    if (ImGuiExt::DimmedIconToggle(ICON_VS_TERMINAL, &showConsole)) {
                        m_showConsole.get(provider) = showConsole;
                    }

                    ImGui::SameLine(0, 5_scaled);

                    if (ImGuiExt::DimmedIconButton(ICON_VS_SETTINGS_GEAR, ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
                        ImGui::OpenPopup("Pattern Settings");
                    }

                    ImGui::SameLine(0, 0);

                    ImGui::SetNextWindowPos(ImVec2(ImGui::GetWindowPos().x, ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y * 2), ImGuiCond_Always, ImVec2(0.0F, 1.0F));
                    ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetWindowSize().x, 0.0F), ImVec2(ImGui::GetWindowSize().x, FLT_MAX));
                    if (ImGui::BeginPopup("Pattern Settings")) {
                        this->drawPatternSettings();
                        ImGui::EndPopup();
                    }

                    ImGui::SameLine();
                    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                    ImGui::SameLine();

                    if (const auto max = runtime.getMaximumPatternCount(); max >= std::numeric_limits<u64>::max()) {
                        ImGuiExt::TextFormatted("{}", runtime.getCreatedPatternCount());
                    } else {
                        ImGuiExt::TextFormatted("{} / {}",
                                             runtime.getCreatedPatternCount(),
                                             runtime.getMaximumPatternCount());
                    }
                }
            }
        }

        View::discardNavigationRequests();
    }

    void ViewPatternEditor::historyInsert(std::array<std::string,256> &history, u32 &size, u32 &index, const std::string &value) {
        for (u64 i = 0; i < size; i++) {
            if (history[i] == value)
                return;
        }

        if (size < 256){
            history[size] = value;
            size++;
        } else {
            index = (index - 1) % 256;
            history[index] = value;
            index = (index + 1) % 256;
        }
    }

    void ViewPatternEditor::drawTextEditorFindReplacePopup(ui::TextEditor *textEditor) {
        static bool replace = false;
        static bool selectionExcluded = false;
        static bool excludeChanged = false;
        auto provider = ImHexApi::Provider::get();
        ui::TextEditor::FindReplaceHandler *findReplaceHandler = textEditor->getFindReplaceHandler();
        ImGuiWindowFlags popupFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar;
        if (ImGui::BeginPopup("##text_editor_view_find_replace_popup", popupFlags)) {
            ImGuiIO &io = ImGui::GetIO();
            static std::string findWord;
            static bool requestFocus = false;
            static i64 position = 0;
            static i64 count = 0;
            static bool updateCount = false;
            static bool canReplace = true;
            static bool clearCounter = true;
            static bool clearReplaceResult = true;
            if (ImGui::IsWindowAppearing()) {

                // Use selection as find word if there is one, otherwise use the word under the cursor
                if (!textEditor->hasSelection())
                    textEditor->getLines().selectWordUnderCursor();

                findWord = textEditor->getSelectedText();

                // Find all matches to findWord
                findReplaceHandler->findAllMatches();
                findReplaceHandler->setFindWord(findWord);
                requestFocus = true;
                updateCount = true;
                canReplace = m_focusedSubWindowName.contains(TextEditorView);
                clearCounter = true;
                clearReplaceResult = true;
            }
            bool enter     = ImGui::IsKeyPressed(ImGuiKey_Enter, false)         || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
            bool upArrow   = ImGui::IsKeyPressed(ImGuiKey_UpArrow, false)       || (ImGui::IsKeyPressed(ImGuiKey_Keypad8, false) && io.InputQueueCharacters.empty());
            bool downArrow = ImGui::IsKeyPressed(ImGuiKey_DownArrow, false)     || (ImGui::IsKeyPressed(ImGuiKey_Keypad2, false) && io.InputQueueCharacters.empty());
            bool shift     = ImGui::IsKeyDown(ImGuiKey_LeftShift)               || ImGui::IsKeyDown(ImGuiKey_RightShift);

            std::string childName;
            if (m_focusedSubWindowName.contains(ConsoleView))
                childName = "##console_find_replace";
            else if (m_focusedSubWindowName.contains(TextEditorView))
                childName = "##text_editor_find_replace";
            else
                return;
            ImGui::BeginChild(childName.c_str(), ImVec2(), ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY);

            if (ImGui::BeginTable("##text_editor_find_replace_table", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
                ImGui::TableNextRow();
                float firstRowStart = ImGui::GetCursorPosX();
                ImGui::TableNextColumn();
                static bool requestFocusFind = false;
                static bool requestFocusReplace = false;
                bool oldReplace = m_replaceMode;

                if (canReplace)
                    ImGuiExt::DimmedIconToggle(ICON_VS_TRIANGLE_DOWN, ICON_VS_TRIANGLE_RIGHT, &m_replaceMode);
                else
                    m_replaceMode = false;
                if (oldReplace != m_replaceMode) {
                    if (m_replaceMode)
                        requestFocusReplace = true;
                    else
                        requestFocusFind = true;
                }

                findReplaceHandler->setEnableDraw(true);
                findReplaceHandler->getExcludedMatches().setEnableDraw(m_replaceMode);
                ImGui::TableNextColumn();

                static int findFlags = ImGuiInputTextFlags_None;

                std::string hint = "hex.builtin.view.pattern_editor.find_hint"_lang.operator std::string();
                if (m_findHistorySize > 0) {
                    hint += " (";
                    hint += ICON_BI_DATA_TRANSFER_BOTH;
                    hint += "hex.builtin.view.pattern_editor.find_hint_history"_lang.operator std::string();
                }

                static bool enterPressedReplace = false;
                static bool enterPressedFind = false;

                static float adjust = 0.0f;
                if (adjust >= ImGui::GetFontSize() * 12)
                    adjust = 0.0f;
                ImGui::PushItemWidth((ImGui::GetFontSize() * 12) - adjust);
                if (ImGui::InputTextWithHint("###findInputTextWidget", hint.c_str(), findWord, findFlags) || enter ) {
                    if (enter)
                        enterPressedFind = true;

                    requestFocusFind = true;
                    if (findReplaceHandler->setFindWord(findWord))
                        clearCounter = true;
                }

                if ((!m_replaceMode && requestFocus) || requestFocusFind) {
                    ImGui::SetKeyboardFocusHere(-1);
                    requestFocus = false;
                    requestFocusFind = false;
                }

                if (ImGui::IsItemActive() && (upArrow || downArrow) && m_findHistorySize > 0) {

                    if (upArrow)
                        m_findHistoryIndex = (m_findHistoryIndex + m_findHistorySize - 1) % m_findHistorySize;

                    if (downArrow)
                        m_findHistoryIndex = (m_findHistoryIndex + 1) % m_findHistorySize;

                    findWord = m_findHistory[m_findHistoryIndex];
                    if (findReplaceHandler->setFindWord(findWord))
                        clearCounter = true;

                    if (ImGuiInputTextState* input_state = ImGui::GetInputTextState(ImGui::GetID("###findInputTextWidget")))
                        input_state->ReloadUserBufAndMoveToEnd();
                    requestFocusFind = true;
                }
                ImGui::PopItemWidth();

                ImGui::SameLine();

                bool matchCase = findReplaceHandler->getMatchCase();

                // Allow shortcut to toggle case sensitivity
                Shortcut shortcut = ShortcutManager::getShortcutByName({"hex.builtin.view.pattern_editor.shortcut.match_case_toggle"_unlocalized}, this);
                bool matchCasePressed = areShortcutKeysPressed(shortcut);

                if (ImGuiExt::DimmedIconToggle(ICON_VS_CASE_SENSITIVE, &matchCase) || matchCasePressed) {
                    if (matchCasePressed)
                        matchCase = !matchCase;
                    if (findReplaceHandler->setMatchCase(matchCase))
                        clearCounter = true;
                }
                if (ImGui::IsItemHovered()) {
                    std::string tooltip = "hex.builtin.view.pattern_editor.match_case_tooltip"_lang.get();
                    if (shortcut != Shortcut::None) {
                        tooltip += " ";
                        tooltip += shortcut.toString();
                    }
                    if (ImGui::BeginTooltip()) {
                        ImGui::TextUnformatted(tooltip.c_str());
                        ImGui::EndTooltip();
                    }
                }

                ImGui::SameLine();

                bool matchWholeWord = findReplaceHandler->getWholeWord();

                // Allow shortcut to toggle whole word
                shortcut = ShortcutManager::getShortcutByName({"hex.builtin.view.pattern_editor.shortcut.whole_word_toggle"_unlocalized}, this);
                bool wholeWordPressed = areShortcutKeysPressed(shortcut);

                if (ImGuiExt::DimmedIconToggle(ICON_VS_WHOLE_WORD, &matchWholeWord) || wholeWordPressed) {
                    if (wholeWordPressed)
                        matchWholeWord = !matchWholeWord;
                    if (findReplaceHandler->setWholeWord(matchWholeWord))
                        clearCounter = true;
                }
                if (ImGui::IsItemHovered()) {
                    std::string tooltip = "hex.builtin.view.pattern_editor.whole_word_tooltip"_lang.get();
                    if (shortcut != Shortcut::None) {
                        tooltip += " ";
                        tooltip += shortcut.toString();
                    }
                    if (ImGui::BeginTooltip()) {
                        ImGui::TextUnformatted(tooltip.c_str());
                        ImGui::EndTooltip();
                    }
                }
                ImGui::SameLine();

                bool useRegex = findReplaceHandler->getFindRegEx();

                // Allow shortcut to toggle regex
                shortcut = ShortcutManager::getShortcutByName({"hex.builtin.view.pattern_editor.shortcut.regex_toggle"_unlocalized}, this);
                bool useRegExPressed = areShortcutKeysPressed(shortcut);

                if (ImGuiExt::DimmedIconToggle(ICON_VS_REGEX, &useRegex) || useRegExPressed) {
                    if (useRegExPressed)
                        useRegex = !useRegex;
                    if (findReplaceHandler->setFindRegEx(useRegex))
                        clearCounter = true;
                }
                if (ImGui::IsItemHovered()) {
                    std::string tooltip = "hex.builtin.view.pattern_editor.regex_tooltip"_lang.get();
                    if (shortcut != Shortcut::None) {
                        tooltip += " ";
                        tooltip += shortcut.toString();
                    }
                    if (ImGui::BeginTooltip()) {
                        ImGui::TextUnformatted(tooltip.c_str());
                        ImGui::EndTooltip();
                    }
                }


                static std::string counterString;
                float totalWidth;
                if (m_maxFindCount > 0)
                    totalWidth = ImGui::CalcTextSize(fmt::format("{} {} {}+",m_maxFindCount.get(), "hex.builtin.view.pattern_editor.of"_lang.get(), m_maxFindCount.get()).c_str()).x;
                else
                    totalWidth = ImGui::CalcTextSize("9999 of 9999").x;
                ImVec2 buttonSize;

                if (updateCount && !clearCounter) {
                    updateCount = false;

                    if (position <= 0) {
                        switch (position) {
                            case (0) :
                                counterString = "hex.builtin.view.pattern_editor.no_results"_lang.get();
                                break;
                            case (-1) :
                                counterString = "hex.builtin.view.pattern_editor.invalid_regex"_lang.get();
                                break;
                            case (-2) :
                                counterString = "hex.builtin.view.pattern_editor.nothing_to_search"_lang.get();
                                break;
                            case (-3) :
                                counterString = "hex.builtin.view.pattern_editor.nothing_searched"_lang.get();
                                break;
                            default :
                                counterString = "hex.builtin.view.pattern_editor.unknown_error"_lang.get();
                        }
                    } else {
                        if (m_maxFindCount == 0 || position <= m_maxFindCount)
                            counterString = fmt::format("{} ", position);
                        else if (position > m_maxFindCount)
                            counterString = "? ";
                        counterString += "hex.builtin.view.pattern_editor.of"_lang.operator const char *();
                        if (m_maxFindCount == 0 || count <= m_maxFindCount)
                            counterString += fmt::format(" {}", count);
                        else if (count > m_maxFindCount)
                            counterString += fmt::format(" {}+",m_maxFindCount.get());
                    }
                } else if (clearCounter) {
                    clearCounter = false;
                    counterString = "";
                }
                auto resultSize = ImGui::CalcTextSize(counterString.c_str());
                if (totalWidth > resultSize.x) {
                    buttonSize = ImVec2(totalWidth + 2 - resultSize.x, resultSize.y);
                    adjust = 0.0f;
                } else if (resultSize.x > totalWidth) {
                    buttonSize = ImVec2(2, resultSize.y);
                    adjust =  resultSize.x - totalWidth;
                } else {
                    adjust = 0.0f;
                     buttonSize = ImVec2(2, resultSize.y);
                }

                ImGui::SameLine();
                ImGui::TextUnformatted(counterString.c_str());

                ImGui::SameLine();
                ImGui::InvisibleButton("##find_result_padding", buttonSize);

                ImGui::SameLine();
                shortcut = ShortcutManager::getShortcutByName({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.find_next"_unlocalized }, this);
                bool findNextPressed = areShortcutKeysPressed(shortcut);
                static bool downArrowFind = false;
                if (ImGuiExt::IconButton(ICON_VS_ARROW_DOWN, ImVec4(1, 1, 1, 1)) || findNextPressed)
                    downArrowFind = true;

                if (ImGui::IsItemHovered()) {
                    std::string tooltip = "hex.builtin.view.pattern_editor.find_next_tooltip"_lang.get();
                    if (shortcut != Shortcut::None) {
                        tooltip += " ";
                        tooltip += shortcut.toString();
                    }
                    if (ImGui::BeginTooltip()) {
                        ImGui::TextUnformatted(tooltip.c_str());
                        ImGui::EndTooltip();
                    }
                }
                ImGui::SameLine();
                float iconSize = ImGui::CalcTextSize(ICON_VS_ARROW_UP).x + ImGui::GetStyle().FramePadding.x * 2.0F;
                float firstRowWidth = ImGui::GetCursorPosX() - firstRowStart + iconSize;

                shortcut = ShortcutManager::getShortcutByName({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.find_previous"_unlocalized}, this);
                bool findPreviousPressed = areShortcutKeysPressed(shortcut);
                static bool upArrowFind = false;
                if (ImGuiExt::IconButton(ICON_VS_ARROW_UP, ImVec4(1, 1, 1, 1)) || findPreviousPressed)
                    upArrowFind = true;

                if (ImGui::IsItemHovered()) {
                    std::string tooltip = "hex.builtin.view.pattern_editor.find_previous_tooltip"_lang.get();
                    if (shortcut != Shortcut::None) {
                        tooltip += " ";
                        tooltip += shortcut.toString();
                    }
                    if (ImGui::BeginTooltip()) {
                        ImGui::TextUnformatted(tooltip.c_str());
                        ImGui::EndTooltip();
                    }
                }


                bool excludeSelection = false;
                static std::string replaceWord;
                static std::string replaceResult;
                if (m_replaceMode) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TableNextColumn();

                    static int replaceFlags = ImGuiInputTextFlags_None;

                    hint = "hex.builtin.view.pattern_editor.replace_hint"_lang.operator std::string();
                    if (m_replaceHistorySize > 0) {
                        hint += " (";
                        hint += ICON_BI_DATA_TRANSFER_BOTH;
                        hint += "hex.builtin.view.pattern_editor.replace_hint_history"_lang.operator std::string();
                    }

                    static float adjustReplace = 0.0f;
                    if (adjustReplace >= ImGui::GetFontSize() * 12)
                        adjustReplace = 0.0f;
                    ImGui::PushItemWidth((ImGui::GetFontSize() * 12) - adjustReplace);
                    if (ImGui::InputTextWithHint("###replaceInputTextWidget", hint.c_str(), replaceWord, replaceFlags) || enter) {
                        if (enter)
                            enterPressedReplace = true;
                        requestFocusReplace = true;
                        if (findReplaceHandler->setReplaceWord(replaceWord))
                             clearReplaceResult = true;
                    }

                    if (requestFocus || requestFocusReplace) {
                        ImGui::SetKeyboardFocusHere(-1);
                        requestFocus = false;
                        requestFocusReplace = false;
                    }

                    if (ImGui::IsItemActive() && (upArrow || downArrow) && m_replaceHistorySize > 0) {
                        if (upArrow)
                            m_replaceHistoryIndex = (m_replaceHistoryIndex + m_replaceHistorySize - 1) % m_replaceHistorySize;
                        if (downArrow)
                            m_replaceHistoryIndex = (m_replaceHistoryIndex + 1) % m_replaceHistorySize;

                        replaceWord = m_replaceHistory[m_replaceHistoryIndex];
                        if (findReplaceHandler->setReplaceWord(replaceWord))
                            clearReplaceResult = true;
                        if (ImGuiInputTextState* input_state = ImGui::GetInputTextState(ImGui::GetID("###replaceInputTextWidget")))
                            input_state->ReloadUserBufAndMoveToEnd();
                        requestFocusReplace = true;
                    }

                    ImGui::PopItemWidth();

                    ImGui::SameLine();
                    if (position > 0)
                        selectionExcluded = findReplaceHandler->getMatches()[position - 1].excluded;
                    else
                        selectionExcluded = false;
                    shortcut = ShortcutManager::getShortcutByName({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.replace_selected"_unlocalized }, this);
                    bool replacePressed = areShortcutKeysPressed(shortcut);
                    ImGui::BeginDisabled(selectionExcluded);

                    if (ImGuiExt::IconButton(ICON_VS_REPLACE, ImVec4(1, 1, 1, 1)) || replacePressed)
                        replace = true;
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered()) {
                        std::string tooltip = "hex.builtin.view.pattern_editor.replace_tooltip"_lang.get();
                        if (shortcut != Shortcut::None) {
                            tooltip += " ";
                            tooltip += shortcut.toString();
                        }
                        if (ImGui::BeginTooltip()) {
                            ImGui::TextUnformatted(tooltip.c_str());
                            ImGui::EndTooltip();
                        }
                    }

                    ImGui::SameLine();
                    shortcut = ShortcutManager::getShortcutByName({"hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.replace_all"_unlocalized}, this);
                    bool replaceAllPressed = areShortcutKeysPressed(shortcut);

                    if (ImGuiExt::IconButton(ICON_VS_REPLACE_ALL, ImVec4(1, 1, 1, 1)) || replaceAllPressed) {
                        findReplaceHandler->setReplaceWord(replaceWord);
                        historyInsert(m_replaceHistory,m_replaceHistorySize, m_replaceHistoryIndex, replaceWord);
                        count = findReplaceHandler->replaceAll();
                        if (count == 1)
                            replaceResult = "hex.builtin.view.pattern_editor.replace_result_single"_lang.get();
                        else if (count > 1)
                            replaceResult = fmt::format("hex.builtin.view.pattern_editor.replace_result_plural"_lang, count);
                        else
                            replaceResult = "hex.builtin.view.pattern_editor.replace_result_none"_lang.get();
                        count = findReplaceHandler->getMatches().size();
                        requestFocusFind = true;
                    }
                    if (ImGui::IsItemHovered()) {
                        std::string tooltip = "hex.builtin.view.pattern_editor.replace_all_tooltip"_lang.get();
                        if (shortcut != Shortcut::None) {
                            tooltip += " ";
                            tooltip += shortcut.toString();
                        }
                        if (ImGui::BeginTooltip()) {
                            ImGui::TextUnformatted(tooltip.c_str());
                            ImGui::EndTooltip();
                        }
                    }

                    ImGui::SameLine();

                    shortcut = ShortcutManager::getShortcutByName({"hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.exclude"_unlocalized}, this);
                    bool excludePressed = areShortcutKeysPressed(shortcut);

                    if (selectionExcluded) {
                        if (ImGuiExt::IconButton(ICON_VS_SIGN_IN,  ImVec4(1, 1, 1, 1)) || excludePressed) {
                            excludeSelection = false;
                            excludeChanged = true;
                            replaceResult = "hex.builtin.view.pattern_editor.replace_include"_lang.get();
                        }
                    } else if (ImGuiExt::IconButton(ICON_VS_SIGN_OUT, ImVec4(1, 1, 1, 1)) || excludePressed) {
                        excludeSelection = true;
                        excludeChanged = true;
                        replaceResult = "hex.builtin.view.pattern_editor.replace_exclude"_lang.get();
                    }

                    if (ImGui::IsItemHovered()) {
                        std::string tooltip;
                        if (selectionExcluded)
                            tooltip = "hex.builtin.view.pattern_editor.include_tooltip"_lang.get();
                        else
                             tooltip = "hex.builtin.view.pattern_editor.exclude_tooltip"_lang.get();
                        if (shortcut != Shortcut::None) {
                            tooltip += " ";
                            tooltip += shortcut.toString();
                        }
                        if (ImGui::BeginTooltip()) {
                            ImGui::TextUnformatted(tooltip.c_str());
                            ImGui::EndTooltip();
                        }
                    }

                    ImGui::SameLine();

                    if (clearReplaceResult) {
                        replaceResult.clear();
                        clearReplaceResult = false;
                    }

                    float replaceWidthLeft = firstRowWidth - (ImGui::GetCursorPosX() - firstRowStart);
                    auto replaceResultSize = ImGui::CalcTextSize(replaceResult.c_str());

                    if (replaceWidthLeft > replaceResultSize.x) {
                        buttonSize = ImVec2(replaceWidthLeft + 2 - replaceResultSize.x, replaceResultSize.y);
                        adjustReplace = 0.0f;
                    } else if (replaceResultSize.x > replaceWidthLeft) {
                        buttonSize = ImVec2(2, replaceResultSize.y);
                        adjustReplace =  replaceResultSize.x - replaceWidthLeft;
                    } else {
                        adjustReplace = 0.0f;
                        buttonSize = ImVec2(2, replaceResultSize.y);
                    }

                    if (!replaceResult.empty())
                        ImGui::TextUnformatted(replaceResult.c_str());


                    ImGui::SameLine();
                    ImGui::InvisibleButton("##replace_result_padding", buttonSize);
                }
                ImGui::EndTable();

                if (excludeChanged) {
                    if (excludeSelection)
                        findReplaceHandler->exclude();
                    else
                        findReplaceHandler->include();
                    position = findReplaceHandler->findMatch();
                    count = findReplaceHandler->getMatches().size();
                    updateCount = true;
                    excludeChanged = false;
                }

                if (downArrowFind || upArrowFind || enterPressedFind) {
                    historyInsert(m_findHistory, m_findHistorySize, m_findHistoryIndex, findWord);
                    findReplaceHandler->setForward(!shift && !upArrowFind);
                    position = findReplaceHandler->findMatch();
                    count = findReplaceHandler->getMatches().size();
                    updateCount = true;
                    downArrowFind = false;
                    upArrowFind = false;
                    requestFocusFind = true;
                    enterPressedFind = false;
                    clearReplaceResult = true;
                }

                if (replace || enterPressedReplace) {
                    historyInsert(m_replaceHistory, m_replaceHistorySize, m_replaceHistoryIndex, replaceWord);
                    auto countBeforeReplace = findReplaceHandler->getMatches().size();
                    position = findReplaceHandler->replace();
                    count = findReplaceHandler->getMatches().size();
                    if (countBeforeReplace != 0 && countBeforeReplace - count > 1)
                         replaceResult = "hex.builtin.view.pattern_editor.replace_result_plural"_lang.get();
                    else if ((countBeforeReplace == 0 && count != 0) || countBeforeReplace - count == 1)
                        replaceResult = "hex.builtin.view.pattern_editor.replace_result_single"_lang.get();
                    else
                        replaceResult = "hex.builtin.view.pattern_editor.replace_result_none"_lang.get();
                    updateCount = true;

                    replace = false;

                    if (enterPressedFind) {
                        enterPressedFind = false;
                        requestFocusFind = false;
                    }
                    requestFocusReplace = true;
                    enterPressedReplace = false;
                }
            }
            // Escape key to close the popup
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                m_popupWindowHeight = 0;
                findReplaceHandler->getExcludedMatches().setEnableDraw(false);
                findReplaceHandler->setEnableDraw(false);
                findReplaceHandler->resetExcludedMatches();
                selectionExcluded = false;
                excludeChanged = false;
                replace = false;
                m_textEditor.get(provider).setTopMarginChanged(0);
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndChild();
            if (auto window = ImGui::GetCurrentWindow(); window != nullptr) {
                auto height = window->Size.y + m_textEditor.get(provider).getLines().getCharAdvance().y;
                auto heightChange = height - m_popupWindowHeight;
                auto heightChangeChange = heightChange - m_popupWindowHeightChange;
                if (std::fabs(heightChange) < 0.5 && std::fabs(heightChangeChange) > 1.0)
                    textEditor->setTopMarginChanged(height);

                m_popupWindowHeightChange = heightChange;
                m_popupWindowHeight = height;
            }
            ImGui::EndPopup();
            m_findReplacePopupIsClosed = false;
        } else if (!m_findReplacePopupIsClosed) {
            m_findReplacePopupIsClosed = true;
            m_popupWindowHeight = 0;
            findReplaceHandler->getExcludedMatches().setEnableDraw(false);
            findReplaceHandler->setEnableDraw(false);
            findReplaceHandler->resetExcludedMatches();
            selectionExcluded = false;
            excludeChanged = false;
            replace = false;
            textEditor->setTopMarginChanged(0);
        }
    }

    void ViewPatternEditor::drawTextEditorGotoLinePopup(ui::TextEditor *textEditor) {
        ImGuiWindowFlags popupFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar;
        if (ImGui::BeginPopup("##text_editor_view_goto_line_popup", popupFlags)) {
            std::string childName;
            if (m_focusedSubWindowName.contains(ConsoleView))
                childName = "##console_goto_line";
            else if (m_focusedSubWindowName.contains(TextEditorView))
                childName = "##text_editor_goto_line";
            else
                return;
            ImGui::BeginChild(childName.c_str(), ImVec2(), ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY);
            bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
            static i32 line = 1;

            std::string hint = "hex.builtin.view.pattern_editor.goto_line"_lang.operator std::string();
            ImGui::TextUnformatted(hint.c_str());
            ImGui::SameLine();
            ImGui::PushItemWidth(ImGui::CalcTextSize("00000000").x);

            if (ImGui::InputInt("###text_editor_goto_line", &line, 0, 0, ImGuiInputTextFlags_CharsDecimal)) {
                enter = false;
            }
            ImGui::SetKeyboardFocusHere(-1);
            ImGui::PopItemWidth();
            if (enter) {
                ImGui::CloseCurrentPopup();
                if (line < 0)
                    line = textEditor->getTotalLines() + line + 1;
                line = std::clamp(line, 1, textEditor->getTotalLines());
                textEditor->jumpToLine(line - 1);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                m_popupWindowHeight = 0;
                textEditor->setTopMarginChanged(0);
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndChild();
            if (auto window = ImGui::GetCurrentWindow(); window != nullptr) {
                auto height = window->Size.y;
                auto heightChange = height - m_popupWindowHeight;
                auto heightChangeChange = heightChange - m_popupWindowHeightChange;
                if (std::fabs(heightChange) < 0.5 && std::fabs(heightChangeChange) > 1.0)
                    textEditor->setTopMarginChanged(height);

                m_popupWindowHeightChange = heightChange;
                m_popupWindowHeight = height;
            }
            ImGui::EndPopup();
            m_gotoPopupIsClosed = false;
        } else if (!m_gotoPopupIsClosed) {
            m_gotoPopupIsClosed = true;
            m_popupWindowHeight = 0;
            textEditor->setTopMarginChanged(0);
        }
    }

    void ViewPatternEditor::drawConsole(ImVec2 size) {
        auto provider = ImHexApi::Provider::get();
        if (provider == nullptr)
            return;
        auto &consoleEditor = m_consoleEditor.get(provider);

        consoleEditor.setSourceCodeEditor(&m_textEditor.get(provider));
        if (consoleEditor.raiseContextMenu()) {
            RequestOpenPopup::post("hex.builtin.menu.edit");
            consoleEditor.clearRaiseContextMenu();
        }


        if (m_consoleNeedsUpdate) {
            std::scoped_lock lock(m_logMutex);
            auto lineCount = consoleEditor.getTextLines().size();
            if (m_console.get(provider).size() < lineCount || (lineCount == 1 && consoleEditor.getLineText(0).empty())) {
                consoleEditor.setText("");
                lineCount = 0;
            }

            const auto linesToAdd = m_console.get(provider).size() - lineCount;

            for (size_t i = 0; i < linesToAdd; i += 1) {
                consoleEditor.appendLine(m_console.get(provider).at(lineCount + i));
            }
            m_consoleNeedsUpdate = false;
        }

        if (ImGui::BeginChild("##console_border", size, ImGuiChildFlags_Borders)) {
            fonts::CodeEditor().push();
            consoleEditor.render("##console", ImGui::GetContentRegionAvail(), false);
            fonts::CodeEditor().pop();
        }

        ImGui::EndChild();


        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetStyle().FramePadding.y + 1_scaled);
    }

    void ViewPatternEditor::drawEnvVars(std::list<EnvVar> &envVars) {
        static u32 envVarCounter = 1;

        if (ImGui::BeginChild("##env_vars", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            if (envVars.size() <= 1) {
                ImGuiExt::TextOverlay("hex.builtin.view.pattern_editor.no_env_vars"_lang,
                    ImGui::GetWindowPos() + ImGui::GetWindowSize() / 2 + ImVec2(0, ImGui::GetTextLineHeight()),
                    ImGui::GetWindowWidth() * 0.7
                );
            }

            if (ImGui::BeginTable("##env_vars_table", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
                ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.1F);
                ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.4F);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.38F);
                ImGui::TableSetupColumn("Remove", ImGuiTableColumnFlags_WidthStretch, 0.12F);

                int index = 0;
                for (auto iter = envVars.begin(); iter != envVars.end(); ++iter) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();

                    auto &[id, name, value, type] = *iter;

                    ImGui::PushID(index++);
                    ON_SCOPE_EXIT { ImGui::PopID(); };

                    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
                    constexpr static std::array Types = { "I", "F", "S", "B" };
                    if (ImGui::BeginCombo("", Types[static_cast<int>(type)])) {
                        for (size_t i = 0; i < Types.size(); i++) {
                            if (ImGui::Selectable(Types[i]))
                                type = static_cast<EnvVarType>(i);
                        }

                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    ImGui::TableNextColumn();

                    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
                    ImGui::InputText("###name", name);
                    ImGui::PopItemWidth();

                    ImGui::TableNextColumn();

                    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
                    switch (type) {
                        using enum EnvVarType;
                        case Integer:
                            {
                                i64 displayValue = i64(hex::get_or<i128>(value, 0));
                                ImGui::InputScalar("###value", ImGuiDataType_S64, &displayValue);
                                value = i128(displayValue);
                                break;
                            }
                        case Float:
                            {
                                auto displayValue = hex::get_or<double>(value, 0.0);
                                ImGui::InputDouble("###value", &displayValue);
                                value = displayValue;
                                break;
                            }
                        case Bool:
                            {
                                auto displayValue = hex::get_or<bool>(value, false);
                                ImGui::Checkbox("###value", &displayValue);
                                value = displayValue;
                                break;
                            }
                        case String:
                            {
                                auto displayValue = hex::get_or<std::string>(value, "");
                                ImGui::InputText("###value", displayValue);
                                value = displayValue;
                                break;
                            }
                    }
                    ImGui::PopItemWidth();

                    ImGui::TableNextColumn();

                    if (ImGuiExt::IconButton(ICON_VS_ADD, ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
                        envVars.insert(std::next(iter), { envVarCounter++, "", i128(0), EnvVarType::Integer });
                    }

                    ImGui::SameLine();

                    ImGui::BeginDisabled(envVars.size() <= 1);
                    {
                        if (ImGuiExt::IconButton(ICON_VS_REMOVE, ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
                            const bool isFirst = iter == envVars.begin();
                            const bool isLast  = std::next(iter) == envVars.end();
                            envVars.erase(iter);

                            if (isFirst)
                                iter = envVars.begin();
                            if (isLast)
                                iter = std::prev(envVars.end());
                        }
                    }
                    ImGui::EndDisabled();
                }

                ImGui::EndTable();
            }
        }
        ImGui::EndChild();
    }

    void ViewPatternEditor::drawVariableSettings(std::map<std::string, PatternVariable> &patternVariables) {
        auto provider = ImHexApi::Provider::get();
        if (ImGui::BeginChild("##settings", ImGui::GetContentRegionAvail(), true, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            if (patternVariables.empty()) {
                ImGuiExt::TextOverlay("hex.builtin.view.pattern_editor.no_in_out_vars"_lang, ImGui::GetWindowPos() + ImGui::GetWindowSize() / 2, ImGui::GetWindowWidth() * 0.7);
            }

            if (ImGui::BeginTable("##in_out_vars_table", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_RowBg)) {
                ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

                for (auto &[name, variable] : patternVariables) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();

                    ImGui::TextUnformatted(name.c_str());

                    ImGui::TableNextColumn();

                    ImGui::PushItemWidth(-1);
                    if (variable.outVariable) {
                        ImGuiExt::TextFormattedSelectable("{}", variable.value.value_or(std::string()).toString(true).c_str());
                    } else if (variable.inVariable) {
                        const std::string label { "##" + name };

                        if (pl::core::Token::isSigned(variable.type)) {
                            auto buffer = variable.value.has_value() ? variable.value->toString(true) : std::string();
                            if (ImGui::InputTextWithHint(label.c_str(), "hex.builtin.view.pattern_editor.in_default_value"_lang, buffer, ImGuiInputTextFlags_CharsDecimal)) {
                                if (buffer.empty()) {
                                    variable.value.reset();
                                    m_hasUnparsedChanges.get(provider) = true;
                                } else if (const auto value = wolv::util::from_chars<i64>(buffer); value.has_value()) {
                                    variable.value = i128(*value);
                                    m_hasUnparsedChanges.get(provider) = true;
                                }
                            }
                        } else if (pl::core::Token::isUnsigned(variable.type)) {
                            auto buffer = variable.value.has_value() ? variable.value->toString(true) : std::string();
                            if (ImGui::InputTextWithHint(label.c_str(), "hex.builtin.view.pattern_editor.in_default_value"_lang, buffer, ImGuiInputTextFlags_CharsDecimal)) {
                                if (buffer.empty()) {
                                    variable.value.reset();
                                    m_hasUnparsedChanges.get(provider) = true;
                                } else if (const auto value = wolv::util::from_chars<u64>(buffer); value.has_value()) {
                                    variable.value = u128(*value);
                                    m_hasUnparsedChanges.get(provider) = true;
                                }
                            }
                        } else if (pl::core::Token::isFloatingPoint(variable.type)) {
                            auto buffer = variable.value.has_value() ? variable.value->toString(true) : std::string();
                            if (ImGui::InputTextWithHint(label.c_str(), "hex.builtin.view.pattern_editor.in_default_value"_lang, buffer, ImGuiInputTextFlags_CharsScientific)) {
                                if (buffer.empty()) {
                                    variable.value.reset();
                                    m_hasUnparsedChanges.get(provider) = true;
                                } else if (const auto value = wolv::util::from_chars<double>(buffer); value.has_value()) {
                                    variable.value = *value;
                                    m_hasUnparsedChanges.get(provider) = true;
                                }
                            }
                        } else if (variable.type == pl::core::Token::ValueType::Boolean) {
                            ImGui::SameLine(0, ImGui::GetContentRegionAvail().x - ImGui::GetTextLineHeightWithSpacing());
                            const bool hasValue = variable.value.has_value();
                            auto value = hex::get_or<bool>(variable.value.value_or(false), false);
                            ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, !hasValue);
                            if (ImGui::Checkbox(label.c_str(), &value)) {
                                variable.value = value;
                                if (value && !hasValue)
                                    variable.value = true;
                                else if (!value && hasValue)
                                    variable.value = false;
                                else
                                    variable.value.reset();

                                m_hasUnparsedChanges.get(provider) = true;
                            }
                            ImGui::PopItemFlag();
                        } else if (variable.type == pl::core::Token::ValueType::Character) {
                            std::array<char, 2> buffer = { hex::get_or<char>(variable.value.value_or('\x00'), '\x00') };
                            if (ImGui::InputTextWithHint(label.c_str(), "hex.builtin.view.pattern_editor.in_default_value"_lang, buffer.data(), buffer.size())) {
                                if (buffer[0] == '\x00')
                                    variable.value.reset();
                                else
                                    variable.value = buffer[0];
                                m_hasUnparsedChanges.get(provider) = true;
                            }
                        } else if (variable.type == pl::core::Token::ValueType::String) {
                            auto buffer = hex::get_or<std::string>(variable.value.value_or(std::string()), "");
                            if (ImGui::InputTextWithHint(label.c_str(), "hex.builtin.view.pattern_editor.in_default_value"_lang, buffer)) {
                                if (buffer.empty())
                                    variable.value.reset();
                                else
                                    variable.value = buffer;
                                m_hasUnparsedChanges.get(provider) = true;
                            }
                        } else if (!variable.cases.empty() && variable.type == pl::core::Token::ValueType::CustomType) {
                            const auto variableValue = variable.value ? hex::get_or<std::string>(*variable.value, "") : "";
                            const bool isDefaultSelected = variableValue.empty();

                            const char* defaultLabel = "hex.builtin.view.pattern_editor.in_default_value"_lang;
                            const char* previewText  = isDefaultSelected ? defaultLabel : variableValue.c_str();

                            if (isDefaultSelected) {
                                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                            }

                            const bool isOpen = ImGui::BeginCombo(label.c_str(), previewText);

                            if (isDefaultSelected) {
                                ImGui::PopStyleColor();
                            }

                            if (isOpen) {
                                ImGui::PushID("##DefaultLabel!!");
                                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                                if (ImGui::Selectable(defaultLabel, isDefaultSelected)) {
                                    variable.value = std::nullopt;
                                    m_hasUnparsedChanges.get(provider) = true;
                                }
                                ImGui::PopStyleColor();
                                ImGui::PopID();

                                if (isDefaultSelected) {
                                    ImGui::SetItemDefaultFocus();
                                }

                                for (const auto& enumCase : variable.cases) {
                                    const bool isSelected = enumCase == variableValue;

                                    if (ImGui::Selectable(enumCase.c_str(), isSelected)) {
                                        variable.value = enumCase;
                                        m_hasUnparsedChanges.get(provider) = true;
                                    }

                                    if (isSelected) {
                                        ImGui::SetItemDefaultFocus();
                                    }
                                }

                                ImGui::EndCombo();
                            }
                        }
                    }
                    ImGui::PopItemWidth();
                }

                ImGui::EndTable();
            }
        }
        ImGui::EndChild();
    }

    void ViewPatternEditor::drawDebugger(ImVec2 size) {
        auto provider = ImHexApi::Provider::get();
        const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();

        if (ImGui::BeginChild("##debugger", size, true)) {
            auto &evaluator = runtime.getInternals().evaluator;
            ui::TextEditor::Breakpoints  breakpoints = m_textEditor.get(provider).getBreakpoints();
            evaluator->setBreakpoints(breakpoints);

            breakpoints = evaluator->getBreakpoints();
            m_textEditor.get(provider).setBreakpoints(breakpoints);

            if (*m_breakpointHit) {
                auto displayValue = [&](const auto &parent, size_t index) {
                    return fmt::format("{0} {1} [{2}]",
                                        "hex.builtin.view.pattern_editor.debugger.scope"_lang,
                                        evaluator->getScopeCount() - index - 1,
                                        parent == nullptr ?
                                        "hex.builtin.view.pattern_editor.debugger.scope.global"_lang :
                                        fmt::format("0x{0:08X}", parent->getOffset())
                    );
                };

                if (evaluator->getScopeCount() > 0) {
                    ImGui::SetNextItemWidth(-1);
                    const auto &currScope = evaluator->getScope(-m_debuggerScopeIndex);
                    if (ImGui::BeginCombo("##scope", displayValue(currScope.parent, m_debuggerScopeIndex).c_str())) {
                        for (size_t i = 0; i < evaluator->getScopeCount(); i++) {
                            auto &scope = evaluator->getScope(-i32(i));

                            if (ImGui::Selectable(displayValue(scope.parent, i).c_str(), i == size_t(m_debuggerScopeIndex))) {
                                m_debuggerScopeIndex = i;
                                m_resetDebuggerVariables = true;
                            }
                        }

                        ImGui::EndCombo();
                    }
                }

                if (m_resetDebuggerVariables) {
                    const auto pauseLine = evaluator->getPauseLine();

                    (*m_debuggerDrawer)->reset();
                    m_resetDebuggerVariables = false;

                    if (pauseLine.has_value())
                        m_textEditor.get(provider).jumpToLine(pauseLine.value() - 1);
                }

                const auto &currScope = evaluator->getScope(-m_debuggerScopeIndex);
                (*m_debuggerDrawer)->draw(*currScope.scope, &runtime, size.y - ImGui::GetTextLineHeightWithSpacing() * 4);
            }
        }
        ImGui::EndChild();
    }

    void ViewPatternEditor::drawAlwaysVisibleContent() {
        auto provider = ImHexApi::Provider::get();
        if (provider == nullptr)
            return;
        auto &textEditor = m_textEditor.get(provider);

        const auto processMessage = [](const auto &message) {
            auto lines = wolv::util::splitString(message, "\n");

            std::ranges::transform(lines, lines.begin(), [](auto line) {
                if (line.size() >= 128)
                    line = wolv::util::trim(line);

                return hex::limitStringLength(line, 128);
            });

            return wolv::util::combineStrings(lines, "\n");
        };

        if (!m_lastEvaluationProcessed) {
            if (m_lastEvaluationResult != 0) {

                ui::TextEditor::ErrorMarkers errorMarkers;
                if (m_callStack.get(provider) != nullptr) {
                    for (const auto &frame : *m_callStack.get(provider) | std::views::reverse) {
                        auto location = frame.node->getLocation();
                        if (location.source != nullptr && location.source->mainSource) {
                            if (m_lastEvaluationError.get(provider).has_value())
                                errorMarkers[ui::TextEditor::Coordinates(location)] = std::make_pair(u32(location.length), processMessage(m_lastEvaluationError.get(provider)->message));
                        }
                    }
                } else {
                    if (m_lastEvaluationError.get(provider).has_value()) {
                        errorMarkers[ui::TextEditor::Coordinates(m_lastEvaluationError.get(provider)->line, 0)] = std::make_pair(0,processMessage(m_lastEvaluationError.get(provider)->message));
                    }
                }


                for (const auto &error : m_lastCompileError.get(provider)) {
                    auto source = error.getLocation().source;
                    if (source != nullptr && source->mainSource) {
                        auto key = ui::TextEditor::Coordinates(error.getLocation());
                        if (!errorMarkers.contains(key) || (u32) errorMarkers[key].first < error.getLocation().length)
                            errorMarkers[key] = std::make_pair(u32(error.getLocation().length), processMessage(error.getMessage()));
                    }
                }

                textEditor.setErrorMarkers(errorMarkers);
            } else {
                for (auto &[name, variable] : m_patternVariables.get(provider)) {
                    if (variable.outVariable && m_lastEvaluationOutVars.get(provider).contains(name))
                        variable.value = m_lastEvaluationOutVars.get(provider).at(name);
                }

                EventHighlightingChanged::post();
            }

            m_lastEvaluationProcessed = true;
            m_executionDone.get(provider) = true;
        }


        if (m_runningParsers == 0) {
            ui::TextEditor::ErrorMarkers errorMarkers;
            auto compilerErrors = m_editorRuntime->getCompileErrors();
            for (const auto &error : compilerErrors) {
                auto source = error.getLocation().source;
                if (source != nullptr && source->mainSource) {
                    auto key = ui::TextEditor::Coordinates(error.getLocation());
                    if (!errorMarkers.contains(key))
                        errorMarkers[key] = std::make_pair(u32(error.getLocation().length), processMessage(error.getMessage()));
                    else if ((u32) errorMarkers[key].first < error.getLocation().length) {
                        errorMarkers.erase(key);
                        errorMarkers[key] = std::make_pair(u32(error.getLocation().length), processMessage(error.getMessage()));
                    }
                }
            }

            textEditor.setErrorMarkers(errorMarkers);
        } else
            textEditor.clearErrorMarkers();

        if (m_shouldAnalyze.get(provider)) {

            if (m_analysisTask.isRunning())
                m_analysisTask.interrupt();
            else {
                m_shouldAnalyze.get(provider) = false;

                m_analysisTask = TaskManager::createBackgroundTask("hex.builtin.task.analyzing_data", [this, provider](Task &task) {
                    if (!m_suggestSupportedPatterns)
                        return;

                    auto foundPatterns = magic::findViablePatterns(provider, m_searchPatternsOnline, &task);

                    if (!foundPatterns.empty()) {
                        std::scoped_lock lock(m_possiblePatternFilesMutex);

                        auto &possiblePatterns = m_possiblePatternFiles.get(provider);

                        possiblePatterns = std::move(foundPatterns);

                        if (m_autoApplyPatterns && possiblePatterns.size() == 1) {
                            loadPatternFile(possiblePatterns.front().patternFilePath, provider, false);
                        } else if (!possiblePatterns.empty() && !m_sourceCode.hasProviderSpecificSource(provider)) {
                            PopupAcceptPattern::open(this);
                        }
                    }
                });
            }
        }

        {
            if (textEditor.isBreakpointsChanged()) {
                ui::TextEditor::Breakpoints breakpoints = textEditor.getBreakpoints();
                textEditor.clearBreakpointsChanged();
                const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();
                auto &evaluator = runtime.getInternals().evaluator;
                if (evaluator) {
                    evaluator->setBreakpoints(breakpoints);
                }
            }

            if (textEditor.isTextChanged()) {
                textEditor.setTextChanged(false);
                m_sourceCode.set(provider, textEditor.getText(hex::ui::TextEditor::Line::LinePart::TabbedChars));
                m_hasUnparsedChanges.get(provider) = true;
                if (m_sourceCode.getBinding(provider).has_value()) {
                    textEditor.getLines().setAllCodeFolds(m_sourceCode.getBinding(provider)->generic_string());
                }
                m_lastEditorChangeTime = std::chrono::steady_clock::now();
            }

            if (m_hasUnparsedChanges.get(provider) && m_runningEvaluators == 0 && m_runningParsers == 0 &&
                (std::chrono::steady_clock::now() - m_lastEditorChangeTime) > std::chrono::seconds(1ll)) {
                    m_changesWereColored = false;
                    m_allStepsCompleted = false;
                    auto code = textEditor.getText();
                    EventPatternEditorChanged::post(code);
                    ContentRegistry::PatternLanguage::addPragma("base_address", [](pl::PatternLanguage &runtime, const std::string &value) {
                        std::ignore = runtime;
                        auto baseAddress = wolv::util::from_chars<u64>(value);
                        if (ImHexApi::Provider::isValid()) {
                            u64 dataSize = ImHexApi::Provider::get()->getActualSize();
                            return baseAddress.has_value() && (dataSize == 0 || dataSize - 1 <= std::numeric_limits<u64>::max() - baseAddress.value());
                        }
                        return false;
                    });
                    m_runningParsers += 1;

                    const auto path = m_sourceCode.getBinding(provider).value_or(std::fs::path());
                    m_parsingTask = TaskManager::createBackgroundTask("hex.builtin.task.parsing_pattern", [this, code = std::move(code), path, provider](auto &){
                        this->parsePattern(code, path, provider);

                        if (m_runAutomatically)
                            m_triggerAutoEvaluate = true;
                    });
                m_hasUnparsedChanges.get(provider) = false;
            }

            if (provider->isAvailable() && m_triggerAutoEvaluate.exchange(false)) {
                this->evaluatePattern(textEditor.getText(), provider);
            }

            if (!m_parsingTask.isRunning() && m_runningParsers > 0)
                m_runningParsers = 0;

            if (m_runningHighlighters > 0 && (m_hasUnparsedChanges.get(provider) || m_runningParsers > 0))
                interrupt();
            else if (m_runningHighlighters == 0 && !m_hasUnparsedChanges.get(provider) && m_runningParsers == 0 && !m_changesWereColored && !m_allStepsCompleted) {
                m_identifierHighlighter.get(provider).setViewPatternEditor(this);
                bool restoreInterruptState = false;
                if (interrupted()) {
                    restoreInterruptState = true;
                    resetInterrupt();
                }
                m_identifierHighlighter.get(provider).updateRequiredInputs();
                if (restoreInterruptState)
                    interrupt();
                m_runningHighlighters += 1;
                TaskManager::createBackgroundTask("hex.builtin.task.highlighting_pattern", [this,provider](auto &) { m_identifierHighlighter.get(provider).highlightSourceCode(); });
            } else if (m_changesWereColored && !m_allStepsCompleted) {
                auto result = m_identifierHighlighter.get(provider).setRequestedIdentifierColors();
                if (result == 0) {
                    m_allStepsCompleted = true;
                    if (m_sourceCode.getBinding(provider).has_value()) {
                        auto path = m_sourceCode.getBinding(provider)->generic_string();
                        textEditor.getLines().setAllCodeFolds(path);
                        if (!m_patternInitialized.get(provider)) {
                            textEditor.getLines().applyCodeFoldStates(path);
                            m_patternInitialized.get(provider) = true;
                        }
                    }
                } else {
                    m_changesWereColored = false;
                }
            }

            if (m_dangerousFunctionCalled && !ImGui::IsPopupOpen(ImGuiID(0), ImGuiPopupFlags_AnyPopup)) {
                ui::PopupQuestion::open("hex.builtin.view.pattern_editor.dangerous_function.desc"_unlocalized,
                    [this] {
                        m_dangerousFunctionsAllowed = DangerousFunctionPerms::Allow;
                    }, [this] {
                        m_dangerousFunctionsAllowed = DangerousFunctionPerms::Deny;
                    }
                );

                m_dangerousFunctionCalled = false;
            }
        }
    }


    void ViewPatternEditor::drawPatternTooltip(pl::ptrn::Pattern *pattern) {
        ImGui::PushID(pattern);
        {
            const bool shiftHeld = ImGui::GetIO().KeyShift;
            ImGui::ColorButton(pattern->getVariableName().c_str(), ImColor(pattern->getColor()), ImGuiColorEditFlags_AlphaOpaque);
            ImGui::SameLine(0, 10);
            ImGuiExt::TextFormattedColored(ui::TextEditor::getPalette()[u32(ui::TextEditor::PaletteIndex::BuiltInType)], "{} ", pattern->getFormattedName());
            ImGui::SameLine(0, 5);
            ImGuiExt::TextFormatted("{}", pattern->getDisplayName());
            ImGui::SameLine();
            ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
            ImGui::SameLine();

            if (const auto &inlineVisualizeArgs = pattern->getAttributeArguments("hex::inline_visualize"); !inlineVisualizeArgs.empty()) {
                auto x = ImGui::GetCursorPosX();
                ImGui::Dummy(ImVec2(125_scaled, ImGui::GetTextLineHeight()));
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(x, ImGui::GetCursorPosY() + ImGui::GetStyle().FramePadding.y));
                m_visualizerDrawer->drawVisualizer(ContentRegistry::PatternLanguage::impl::getInlineVisualizers(), inlineVisualizeArgs, *pattern, true);
            } else {
                const auto escapedValue = escapeControlCharacters(pattern->getFormattedValue());
                const auto value = escapedValue.value_or("hex.builtin.inspector.invalid"_lang.get());
                const bool valueValid = pattern->hasValidFormattedValue() && escapedValue.has_value();

                if (!valueValid)
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGuiExt::GetCustomColorU32(ImGuiCustomCol_LoggerError));
                ImGuiExt::TextFormatted("{: <{}} ", hex::limitStringLength(value, 64), shiftHeld ? 40 : 0);
                if (!valueValid)
                    ImGui::PopStyleColor();
            }

            if (shiftHeld) {
                ImGui::Indent();
                if (ImGui::BeginTable("##extra_info", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoClip)) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGuiExt::TextFormatted("{} ", "hex.ui.common.path"_lang);
                    ImGui::TableNextColumn();

                    std::string path;
                    {
                        std::vector<std::string> pathSegments;
                        const pl::ptrn::Pattern *entry = pattern;
                        while (entry != nullptr) {
                            pathSegments.push_back(entry->getVariableName());
                            entry = entry->getParent();
                        }

                        for (const auto &segment : pathSegments | std::views::reverse) {
                            if (!segment.starts_with('['))
                                path += '.';

                            path += segment;
                        }

                        if (path.starts_with('.'))
                            path = path.substr(1);
                    }

                    ImGui::Indent();
                    ImGui::PushTextWrapPos(500_scaled);
                    ImGuiExt::TextFormattedWrapped("{}", path);
                    ImGui::PopTextWrapPos();
                    ImGui::Unindent();

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGuiExt::TextFormatted("{} ", "hex.ui.common.type"_lang);
                    ImGui::TableNextColumn();
                    ImGui::Indent();
                    ImGuiExt::TextFormatted("{}", pattern->getFormattedName());
                    ImGui::Unindent();

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGuiExt::TextFormatted("{} ", "hex.ui.common.address"_lang);
                    ImGui::TableNextColumn();
                    ImGui::Indent();
                    ImGuiExt::TextFormatted("0x{:08X}", pattern->getOffset());
                    ImGui::Unindent();

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGuiExt::TextFormatted("{} ", "hex.ui.common.size"_lang);
                    ImGui::TableNextColumn();
                    ImGui::Indent();
                    ImGuiExt::TextFormatted("{}", hex::toByteString(pattern->getSize()));
                    ImGui::Unindent();

                    {
                        const auto provider = ImHexApi::Provider::get();
                        const auto baseAddress = provider != nullptr ? provider->getBaseAddress() : 0x00;
                        const auto parent = pattern->getParent();
                        const auto parentAddress = parent == nullptr ? baseAddress : parent->getOffset();
                        const auto parentSize = parent == nullptr ? baseAddress : parent->getSize();
                        const auto patternAddress = pattern->getOffset();

                        if (patternAddress >= parentAddress && patternAddress + pattern->getSize() <= parentAddress + parentSize) {
                            ImGui::TableNextRow();
                            ImGui::TableNextColumn();
                            ImGuiExt::TextFormatted("{} ", "hex.builtin.view.pattern_editor.tooltip.parent_offset"_lang);
                            ImGui::TableNextColumn();
                            ImGui::Indent();
                            ImGuiExt::TextFormatted("0x{:02X}", pattern->getOffset() - parentAddress);
                            ImGui::Unindent();
                        }
                    }

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGuiExt::TextFormatted("{} ", "hex.ui.common.endian"_lang);
                    ImGui::TableNextColumn();
                    ImGui::Indent();
                    ImGuiExt::TextFormatted("{}", pattern->getEndian() == std::endian::little ? "hex.ui.common.little"_lang : "hex.ui.common.big"_lang);
                    ImGui::Unindent();

                    if (const auto &comment = pattern->getComment(); !comment.empty()) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGuiExt::TextFormatted("{} ", "hex.ui.common.comment"_lang);
                        ImGui::TableNextColumn();
                        ImGui::Indent();
                        ImGuiExt::TextFormattedWrapped("\"{}\"", comment);
                        ImGui::Unindent();
                    }

                    ImGui::EndTable();
                }

                if (const auto &visualizeArgs = pattern->getAttributeArguments("hex::visualize"); !visualizeArgs.empty()) {
                    m_visualizerDrawer->drawVisualizer(ContentRegistry::PatternLanguage::impl::getVisualizers(), visualizeArgs, *pattern, m_tooltipJustOpened);
                }

                ImGui::Unindent();

                m_tooltipJustOpened = false;
            } else {
                m_tooltipJustOpened = true;
            }
        }

        ImGui::PopID();
    }

    bool ViewPatternEditor::loadPatternFile(const std::fs::path &path, prv::Provider *provider, bool trackFile) {
        if (auto *data = FileBackedProviderDataRegistry::get("hex.builtin.pattern-source");
            data != nullptr && data->hasPendingData(provider) && ProjectManager::hasPath() && !ProjectManager::store()) {
            ui::ToastError::open("hex.builtin.popup.error.project.save"_lang);
            return false;
        }
        std::string code;
        if (trackFile) {
            if (!m_sourceCode.bind(provider, path))
                return false;
            code = m_sourceCode.get(provider);
        } else {
            wolv::io::File file(path, wolv::io::File::Mode::Read);
            if (!file.isValid())
                return false;

            code = file.readString();
            m_sourceCode.unbind(provider);
            m_sourceCode.set(provider, code);
        }
        auto &editor = m_textEditor.get(provider);
        this->evaluatePattern(code, provider);
        editor.setText(code, true);
        editor.getLines().setAllCodeFolds(path.generic_string());
        editor.getLines().applyCodeFoldStates(path.generic_string());

        ContentRegistry::PatternLanguage::addPragma("base_address", [](pl::PatternLanguage &runtime, const std::string &value) {
            std::ignore = runtime;
            auto baseAddress = wolv::util::from_chars<u64>(value);
            if (ImHexApi::Provider::isValid()) {
                u64 dataSize = ImHexApi::Provider::get()->getActualSize();
                return baseAddress.has_value() && (dataSize == 0 || dataSize - 1 <= std::numeric_limits<u64>::max() - baseAddress.value());
            }
            return false;
        });
        m_changesWereColored = false;
        m_allStepsCompleted = false;
        m_runningParsers += 1;
        TaskManager::createBackgroundTask("hex.builtin.task.parsing_pattern", [this, code, provider, path](auto&) {
            this->parsePattern(code, path, provider);
        });
        return true;
    }

    void ViewPatternEditor::parsePattern(const std::string &code, const std::fs::path &path, prv::Provider *provider) {
        ON_SCOPE_EXIT {
            m_changesWereColored = false;
            m_allStepsCompleted = false;
            if (m_runningParsers != 0)
                m_runningParsers -= 1;
        };
        ContentRegistry::PatternLanguage::configureRuntime(*m_editorRuntime, nullptr);
        const auto &ast = m_editorRuntime->parseString(code, wolv::util::toUTF8String(path));
        m_textEditor.get(provider).setLongestLineLength(m_editorRuntime->getInternals().preprocessor->getLongestLineLength());

        auto &patternVariables = m_patternVariables.get(provider);
        auto oldPatternVariables = std::move(patternVariables);

        if (ast.has_value()) {
            for (auto &node : *ast) {
                if (const auto variableDecl = dynamic_cast<pl::core::ast::ASTNodeVariableDecl *>(node.get())) {
                    auto type = variableDecl->getType();
                    if (type == nullptr) {
                        continue;
                    }

                    PatternVariable variable = {
                        .inVariable  = variableDecl->isInVariable(),
                        .outVariable = variableDecl->isOutVariable(),
                        .type        = pl::core::Token::ValueType::CustomType,
                        .value       = std::nullopt,
                        .cases       = {},
                    };

                    i32 declNestLimit = 32; // default evaluation depth
                    while (type && declNestLimit-- > 0) {
                        auto checkType = type->getType();

                        if (const auto typeDecl = std::dynamic_pointer_cast<pl::core::ast::ASTNodeTypeDecl>(checkType); typeDecl != nullptr) {
                            checkType = typeDecl->getType();
                        }

                        if (const auto usingDecl = std::dynamic_pointer_cast<pl::core::ast::ASTNodeTypeApplication>(checkType); usingDecl != nullptr) {
                            if (type == usingDecl) [[unlikely]] {
                                // bad case of forward declarations ending up referencing itself
                                type = nullptr;
                                break;
                            }

                            type = usingDecl;
                            continue;
                        }

                        if (const auto enumDecl = dynamic_cast<pl::core::ast::ASTNodeEnum *>(checkType.get()); enumDecl != nullptr) {
                            if (enumDecl == nullptr) {
                                type = nullptr;
                                break;
                            }

                            for (const auto &key : enumDecl->getEntries() | std::views::keys)
                                variable.cases.push_back(key);
                            break;
                        }


                        if (const auto builtinType = dynamic_cast<pl::core::ast::ASTNodeBuiltinType *>(checkType.get()); builtinType != nullptr) {
                            variable.type = builtinType->getType();
                            break;
                        }

                        type = nullptr;
                        break;
                    }

                    if (type == nullptr || declNestLimit <= 0) {
                        break;
                    }

                    variable.value = oldPatternVariables.contains(variableDecl->getName()) ? oldPatternVariables[variableDecl->getName()].value : std::nullopt;

                    if (variable.inVariable || variable.outVariable) {
                        if (!patternVariables.contains(variableDecl->getName()))
                            patternVariables[variableDecl->getName()] = variable;
                    }
                }
            }
        } else {
            patternVariables = std::move(oldPatternVariables);
        }
    }

    void ViewPatternEditor::evaluatePattern(const std::string &code, prv::Provider *provider) {
        auto lock = std::scoped_lock(ContentRegistry::PatternLanguage::getRuntimeLock());

        ContentRegistry::PatternLanguage::getRuntime().reset();
        EventPatternEvaluating::post();

        m_runningEvaluators += 1;
        m_executionDone.get(provider) = false;

        m_textEditor.get(provider).clearActionables();

        m_consoleEditor.get(provider).clearActionables();
        m_console.get(provider).clear();
        m_consoleEditor.get(provider).setLongestLineLength(0);
        m_consoleNeedsUpdate = true;

        m_consoleEditor.get(provider).setText("");

        m_accessHistory = {};
        m_accessHistoryIndex = 0;

        EventHighlightingChanged::post();

        ContentRegistry::PatternLanguage::addPragma("base_address", [](pl::PatternLanguage &runtime, const std::string &value) {
            auto baseAddress = wolv::util::from_chars<u64>(value);
            u64 dataSize = runtime.getInternals().evaluator->getDataSize();
            if (!baseAddress.has_value() || (dataSize > 0 && dataSize - 1 > std::numeric_limits<u64>::max() - baseAddress.value()))
                return false;

            if (ImHexApi::Provider::isValid())
                ImHexApi::Provider::get()->setBaseAddress(*baseAddress);
            runtime.setDataBaseAddress(*baseAddress);

            return true;
        });

        const auto path = m_sourceCode.getBinding(provider).value_or(std::fs::path());

        TaskManager::createTask("hex.builtin.view.pattern_editor.evaluating"_unlocalized, ProgressValue::None(), [this, code, provider, path](auto &task) {
            // Disable exception tracing to speed up evaluation
            trace::disableExceptionCaptureForCurrentThread();

            auto runtimeLock = std::scoped_lock(ContentRegistry::PatternLanguage::getRuntimeLock());

            auto &runtime = ContentRegistry::PatternLanguage::getRuntime();
            ContentRegistry::PatternLanguage::configureRuntime(runtime, provider);
            runtime.getInternals().evaluator->setBreakpointHitCallback([this, &runtime, provider] {
                m_debuggerScopeIndex = 0;
                m_breakpointHit.get(provider) = true;
                m_debuggerActive.get(provider) = true;
                m_showConsole.get(provider) = true;
                m_resetDebuggerVariables = true;
                auto optPauseLine = runtime.getInternals().evaluator->getPauseLine();
                if (optPauseLine.has_value())
                    m_textEditor.get(provider).jumpToLine(optPauseLine.value() - 1);
                while (m_breakpointHit.get(provider)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100LL));
                }
            });

            task.setInterruptCallback([this, &runtime, provider] {
                m_breakpointHit.get(provider) = false;
                m_debuggerActive.get(provider) = false;
                runtime.abort();
            });

            std::map<std::string, pl::core::Token::Literal> envVars;
            for (const auto &[id, name, value, type] : *m_envVarEntries)
                envVars.insert({ name, value });

            std::map<std::string, pl::core::Token::Literal> inVariables;
            for (auto &[name, variable] : *m_patternVariables) {
                if (variable.inVariable && variable.value.has_value())
                    inVariables[name] = *variable.value;
            }

            runtime.setDangerousFunctionCallHandler([this]{
                m_dangerousFunctionCalled = true;

                while (m_dangerousFunctionsAllowed == DangerousFunctionPerms::Ask) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100LL));
                }

                return m_dangerousFunctionsAllowed == DangerousFunctionPerms::Allow;
            });

            runtime.setLogCallback([this, provider](auto level, const auto& message) {
                std::scoped_lock lock(m_logMutex);

                auto lines = wolv::util::splitString(message, "\n");
                for (auto &line : lines) {
                    if (!wolv::util::trim(line).empty()) {
                        switch (level) {
                            using enum pl::core::LogConsole::Level;

                            case Debug:     line = fmt::format("D: {}", line); break;
                            case Info:      line = fmt::format("I: {}", line); break;
                            case Warning:   line = fmt::format("W: {}", line); break;
                            case Error:     line = fmt::format("E: {}", line); break;
                            default: break;
                        }
                    }
                    if (m_consoleEditor.get(provider).getLongestLineLength() < line.size()) {
                        m_consoleEditor.get(provider).setLongestLineLength(line.size());
                    }
                    m_console.get(provider).emplace_back(line);
                    m_consoleNeedsUpdate = true;
                }
            });

            ON_SCOPE_EXIT {
                runtime.getInternals().evaluator->setDebugMode(false);
                *m_lastEvaluationOutVars = runtime.getOutVariables();

                m_runningEvaluators -= 1;

                m_lastEvaluationProcessed = false;

                std::scoped_lock lock(m_logMutex);
                m_console.get(provider).emplace_back(
                   fmt::format("I: Evaluation took {}", std::chrono::duration<double>(runtime.getLastRunningTime()))
                );
                m_consoleNeedsUpdate = true;
                m_debuggerActive.get(provider) = false;
            };


            m_lastEvaluationResult = runtime.executeString(code, wolv::util::toUTF8String(path), envVars, inVariables);
            if (m_lastEvaluationResult != 0) {
                m_lastEvaluationError.get(provider) = runtime.getEvalError();
                m_lastCompileError.get(provider)    = runtime.getCompileErrors();
                m_callStack.get(provider)           = &runtime.getInternals().evaluator->getCallStack();
                m_showConsole.get(provider)         = true;
            }

            TaskManager::doLater([code] {
                EventPatternExecuted::post(code);
            });
        });
    }

    void ViewPatternEditor::registerEvents() {
        RequestPatternEditorSelectionChange::subscribe(this, [this](u32 line, u32 column) {
            auto provider = ImHexApi::Provider::get();
            if (line == 0)
                return;

            const ui::TextEditor::Coordinates coords = { int(line) - 1, int(column) };
            m_textEditor.get(provider).setCursorPosition(coords);
        });

        RequestTriggerPatternEvaluation::subscribe(this, [this] {
            m_triggerAutoEvaluate = true;
        });

        RequestSetPatternLanguageCode::subscribe(this, [this](const std::string &code) {
            auto provider = ImHexApi::Provider::get();
            if (provider == nullptr)
                return;
            auto &editor = m_textEditor.get(provider);

            editor.setText(code);
            m_sourceCode.set(provider, editor.getText());
            if (m_sourceCode.getBinding(provider).has_value()) {
                auto path = m_sourceCode.getBinding(provider)->generic_string();
                editor.getLines().setAllCodeFolds(path);
                editor.getLines().applyCodeFoldStates(path);
            }
            m_hasUnparsedChanges.get(provider) = true;
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.tab_size"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
            const auto tabSize = value.get<u32>(4);
            m_sourceCode.setTabSize(tabSize);
            if (ImHexApi::Provider::isValid()) {
                m_textEditor.get(ImHexApi::Provider::get()).setTabSize(tabSize);
            }
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.auto_indent"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
            if (ImHexApi::Provider::isValid())
                m_textEditor.get(ImHexApi::Provider::get()).setAutoIndent(value.get<bool>(true));
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.disable_folds"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
            if (ImHexApi::Provider::isValid())
                m_textEditor.get(ImHexApi::Provider::get()).setDisableCodeFolds(value.get<bool>(false));
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.syntactic_highlighting"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
             if (ImHexApi::Provider::isValid())
                m_textEditor.get(ImHexApi::Provider::get()).setEnableHighlighting(value.get<bool>(true));
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.semantic_highlighting"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
            if (ImHexApi::Provider::isValid())
                m_textEditor.get(ImHexApi::Provider::get()).setEnableSemanticHighlighting(value.get<bool>(true));
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.show_white_spaces"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
            if (ImHexApi::Provider::isValid())
                m_textEditor.get(ImHexApi::Provider::get()).setShowWhitespaces(value.get<bool>(false));
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.use_spaces_for_tabs"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
            if (ImHexApi::Provider::isValid())
                m_textEditor.get(ImHexApi::Provider::get()).setUseSpacesForTabs(value.get<bool>(true));
        });

        ContentRegistry::Settings::onChange("hex.builtin.setting.pattern_editor"_unlocalized, "hex.builtin.setting.pattern_editor.auto_complete_delimiters"_unlocalized, [this](const ContentRegistry::Settings::SettingsValue &value) {
            if (ImHexApi::Provider::isValid())
                m_textEditor.get(ImHexApi::Provider::get()).setAutocompleteDelimiters(value.get<bool>(true));
        });

        EventProviderOpened::subscribe(this, [this](prv::Provider *provider) {
            if (!ImHexApi::Provider::isValid())
                return;

            auto &editor = m_textEditor.get(provider);
            editor.setCursorPosition(ui::TextEditor::Coordinates(0, 0),false,false);
            editor.setTabSize(m_tabSize.get());
            editor.setEnableHighlighting(m_colorizeSyntax);
            editor.setEnableSemanticHighlighting(m_colorizeIdentifiers);
            editor.setShowWhitespaces(m_showWhiteSpaces);
            editor.setUseSpacesForTabs(m_useSpacesForTabs);
            editor.setDisableCodeFolds(m_codeFoldsDisabled);
            editor.setAutoIndent(m_autoIndent);
            editor.setAutocompleteDelimiters(m_autocompleteDelimiters);

            auto &consoleEditor = m_consoleEditor.get(provider);
            consoleEditor.setShowWhitespaces(false);
            consoleEditor.setReadOnly(true);
            consoleEditor.setShowCursor(false);
            consoleEditor.setShowLineNumbers(false);
            consoleEditor.getLines().enableCodeFolds(false);
            consoleEditor.setSourceCodeEditor(&editor);
            m_shouldAnalyze.get(provider) = true;
            m_envVarEntries.get(provider).emplace_back(0, "", i128(0), EnvVarType::Integer);

            m_debuggerDrawer.get(provider) = std::make_unique<ui::PatternDrawer>();
        });

        EventProviderChanged::subscribe(this, [this](prv::Provider *oldProvider, prv::Provider *newProvider) {
            if (oldProvider != nullptr) {
                m_scroll.get(oldProvider) = m_textEditor.get(oldProvider).getLines().getScroll();
                m_consoleScroll.get(oldProvider) = m_consoleEditor.get(oldProvider).getLines().getScroll();
            }

            if (newProvider != nullptr) {
                m_sourceCode.setTabSize(m_tabSize);
                auto &textEditor = m_textEditor.get(newProvider);
                textEditor.setTabSize(m_tabSize);
                textEditor.setText(m_sourceCode.get(newProvider));
                textEditor.getLines().setScroll(m_scroll.get(newProvider));
                textEditor.setTextChanged(false);
                textEditor.setEnableHighlighting(m_colorizeSyntax);
                textEditor.setEnableSemanticHighlighting(m_colorizeIdentifiers);
                textEditor.setShowWhitespaces(m_showWhiteSpaces);
                textEditor.setDisableCodeFolds(m_codeFoldsDisabled);
                textEditor.setAutoIndent(m_autoIndent);
                textEditor.setAutocompleteDelimiters(m_autocompleteDelimiters);
                textEditor.getLines().requestUseSavedFoldStates();
                m_hasUnparsedChanges.get(newProvider) = true;
                m_consoleEditor.get(newProvider).setText(wolv::util::combineStrings(m_console.get(newProvider), "\n"));
                m_consoleEditor.get(newProvider).getLines().setScroll(m_consoleScroll.get(newProvider));
            }
        });

    }

    static void createNestedMenu(const std::vector<std::string> &menus, const std::function<void()> &function) {
        if (menus.empty())
            return;

        if (menus.size() == 1) {
            if (menu::menuItem(menus.front().c_str()))
                function();
        } else {
            if (menu::beginMenu(menus.front().c_str())) {
                createNestedMenu({ menus.begin() + 1, menus.end() }, function);
                menu::endMenu();
            }
        }
    }

    void ViewPatternEditor::appendEditorText(const std::string &text) {
        auto provider = ImHexApi::Provider::get();
        m_textEditor.get(provider).appendLine(text);
        m_triggerEvaluation = true;
    }

    void ViewPatternEditor::appendVariable(const std::string &type) {
        const auto &selection = ImHexApi::HexEditor::getSelection();

        appendEditorText(fmt::format("{0} {0}_at_0x{1:02X} @ 0x{1:02X};", type, selection->getStartAddress()));
        AchievementManager::unlockAchievement("hex.builtin.achievement.patterns"_unlocalized, "hex.builtin.achievement.patterns.place_menu.name"_unlocalized);
    }

    void ViewPatternEditor::appendArray(const std::string &type, size_t size) {
        const auto &selection = ImHexApi::HexEditor::getSelection();

        appendEditorText(fmt::format("{0} {0}_array_at_0x{1:02X}[0x{2:02X}] @ 0x{1:02X};", type, selection->getStartAddress(), (selection->getSize() + (size - 1)) / size));
    }

    ui::TextEditor *ViewPatternEditor::getEditorFromFocusedWindow() {

        if (auto provider = ImHexApi::Provider::get(); provider != nullptr) {
            if (m_focusedSubWindowName.contains(ConsoleView)) {
                return &m_consoleEditor.get(provider);
            }
            if (m_focusedSubWindowName.contains(TextEditorView)) {
                return &m_textEditor.get(provider);
            }
            return nullptr;
        }

        return nullptr;
    }

    void ViewPatternEditor::registerMenuItems() {


        /* Open File */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.file.open_pattern"_unlocalized }, ICON_VS_FOLDER_OPENED, 1200, AllowWhileTyping + CTRLCMD + SHIFT + Keys::O, [this] {
            openPatternFile(true);
        }, [] { return ImHexApi::Provider::isValid(); },
        this);

        /* Save */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.file.save_pattern"_unlocalized }, ICON_VS_SAVE, 1350, AllowWhileTyping + CTRLCMD + Keys::S, [this] {
            savePatternToCurrentFile(true);
        },[this] {
            auto provider      = ImHexApi::Provider::get();
            bool providerValid = ImHexApi::Provider::isValid();

            return providerValid && isPatternDirty(provider);
        },
        this);

        /* Save As */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.file.save_pattern_as"_unlocalized }, ICON_VS_SAVE_AS, 1375, AllowWhileTyping + CTRLCMD + SHIFT + Keys::S, [this] {
            savePatternAsNewFile(true);
        },[] {
            return ImHexApi::Provider::isValid();
        },
        this);

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.file"_unlocalized }, 1500, this);

        /* Find */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.find"_unlocalized }, ICON_VS_SEARCH, 1510, AllowWhileTyping + CTRLCMD + Keys::F, [this] {
            m_replaceMode = false;
            m_openFindReplacePopUp = true;
        }, [] { return true; },
        this);

        /* Find Next */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.find_next"_unlocalized }, 1520, AllowWhileTyping + Keys::F3, [this] {
            ui::TextEditor::FindReplaceHandler *findReplaceHandler;
            auto editor = getEditorFromFocusedWindow();
            if ( editor == nullptr) {
                editor = &m_textEditor.get(ImHexApi::Provider::get());
                if (editor == nullptr)
                    return;
            }
            findReplaceHandler = editor->getLines().getFindReplaceHandler();
            findReplaceHandler->setForward(true);
            findReplaceHandler->findMatch();
        }, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr) {
                return ImHexApi::Provider::isValid() && !editor->getLines().getFindReplaceHandler()->getFindWord().empty();
            } else {
                return false;
            }
         },
        []{ return false; },
        this);

        /* Find Previous */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.find_previous"_unlocalized }, 1530, AllowWhileTyping + SHIFT + Keys::F3, [this] {
            ui::TextEditor::FindReplaceHandler *findReplaceHandler;
            auto editor = getEditorFromFocusedWindow();
            if (editor == nullptr) {
                editor = &m_textEditor.get(ImHexApi::Provider::get());
                if (editor == nullptr)
                    return;
            }
            findReplaceHandler = editor->getLines().getFindReplaceHandler();
            findReplaceHandler->setForward(false);
            findReplaceHandler->findMatch();
        }, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr) {
                return ImHexApi::Provider::isValid() && !m_textEditor.get(ImHexApi::Provider::get()).getLines().getFindReplaceHandler()->getFindWord().empty();
            } else {
                return false;
            }
        },
        []{ return false; },
        this);

        /* Replace */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.replace"_unlocalized }, ICON_VS_REPLACE, 1540, AllowWhileTyping + CTRLCMD + Keys::H, [this] {
            m_replaceMode = true;
            m_openFindReplacePopUp = true;
        }, [this] { return m_focusedSubWindowName.contains(TextEditorView); },
        this);

        /* Replace selected */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.replace_selected"_unlocalized }, 1550, Shortcut::None, [this] {
            auto findReplaceHandler = m_textEditor.get(ImHexApi::Provider::get()).getLines().getFindReplaceHandler();
            findReplaceHandler->replace();
        }, [this] { return ImHexApi::Provider::isValid() && !m_textEditor.get(ImHexApi::Provider::get()).getLines().getFindReplaceHandler()->getReplaceWord().empty() && m_focusedSubWindowName.contains(TextEditorView); },
        []{ return false; },
        this);

        /* Replace all except excluded*/
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.replace_all"_unlocalized }, ICON_VS_REPLACE_ALL, 1570, Shortcut::None, [this] {
            m_textEditor.get(ImHexApi::Provider::get()).getLines().getFindReplaceHandler()->replaceAll();
        }, [this] { return ImHexApi::Provider::isValid() && !m_textEditor.get(ImHexApi::Provider::get()).getLines().getFindReplaceHandler()->getReplaceWord().empty() && m_focusedSubWindowName.contains(TextEditorView); },
        this);


        /* Goto Line */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.view.pattern_editor.menu.goto_line"_unlocalized }, ICON_VS_DEBUG_STEP_INTO, 1600, AllowWhileTyping + CTRLCMD + Keys::G, [this] {
            m_openGotoLinePopUp = true;
        }, [] { return true; },
        this);

        /* Import Pattern */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.import"_unlocalized, "hex.builtin.menu.file.import.pattern"_unlocalized }, ICON_VS_FILE_CODE, 5600, Shortcut::None, [this] {
            openPatternFile(false);
        }, ImHexApi::Provider::isValid);

        /* Export Pattern */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized, "hex.builtin.menu.file.export.pattern"_unlocalized }, ICON_VS_FILE_CODE, 7050, Shortcut::None, [this] {
            savePatternAsNewFile(false);
        }, [this] {
            return ImHexApi::Provider::isValid() && !wolv::util::trim(m_textEditor.get(ImHexApi::Provider::get()).getText()).empty();
        });

        /* Undo */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.undo"_unlocalized }, ICON_VS_DISCARD, 1250, AllowWhileTyping + CTRLCMD + Keys::Z, [this] {
            m_textEditor.get(ImHexApi::Provider::get()).undo();
        }, [this] { return ImHexApi::Provider::isValid() && m_textEditor.get(ImHexApi::Provider::get()).canUndo() && m_focusedSubWindowName.contains(TextEditorView); },
        this);

        /* Redo */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.redo"_unlocalized }, ICON_VS_REDO, 1275, AllowWhileTyping + CTRLCMD + Keys::Y, [this] {
            m_textEditor.get(ImHexApi::Provider::get()).redo();
        }, [this] { return ImHexApi::Provider::isValid() && m_textEditor.get(ImHexApi::Provider::get()).canRedo() && m_focusedSubWindowName.contains(TextEditorView); },
        this);

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.edit"_unlocalized }, 1280, this);


        /* Cut */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.cut"_unlocalized }, ICON_VS_COMBINE, 1300, AllowWhileTyping + CTRLCMD + Keys::X, [this] {
            m_textEditor.get(ImHexApi::Provider::get()).cut();
        }, [this] { return ImHexApi::Provider::isValid() && m_textEditor.get(ImHexApi::Provider::get()).hasSelection() && m_focusedSubWindowName.contains(TextEditorView); },
        this);

        /* Copy */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.copy"_unlocalized }, ICON_VS_COPY, 1400, AllowWhileTyping + CTRLCMD + Keys::C, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr) {
                editor->copy();
            } else {
                m_textEditor.get(ImHexApi::Provider::get()).copy();
            }
        }, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                return ImHexApi::Provider::isValid() && editor->hasSelection();
            else
                return false;
        },
        this);

        /* Paste */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.paste"_unlocalized }, ICON_VS_OUTPUT, 1500, AllowWhileTyping + CTRLCMD + Keys::V, [this] {
            m_textEditor.get(ImHexApi::Provider::get()).paste();
        }, [this] { return m_focusedSubWindowName.contains(TextEditorView); },
        this);


        /* Select All */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.select_all"_unlocalized }, ICON_VS_LIST_FLAT, 1650, AllowWhileTyping + CTRLCMD + Keys::A, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->selectAll();
        }, [] { return ImHexApi::Provider::isValid(); },
        this);

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.edit"_unlocalized }, 1700, this);

        /* Convert indentation to spaces */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.convert_indentation_to_spaces"_unlocalized }, ICON_VS_WHITESPACE, 1725, Shortcut::None, [this] {
            m_textEditor.get(ImHexApi::Provider::get()).useSpacesForIndentation();
        }, [] { return ImHexApi::Provider::isValid(); },
        this);

        /* Convert indentation to tabs */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.convert_indentation_to_tabs"_unlocalized }, ICON_VS_INDENT, 1726, Shortcut::None, [this] {
            m_textEditor.get(ImHexApi::Provider::get()).useTabsForIndentation();
        }, [] { return ImHexApi::Provider::isValid(); },
        this);

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.edit"_unlocalized }, 1740, this);

        /* Toggle Breakpoint */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.add_breakpoint"_unlocalized}, ICON_VS_DEBUG_BREAKPOINT_DATA, 1750, Keys::F8 + AllowWhileTyping, [this] {
            const auto lineNumber = m_textEditor.get(ImHexApi::Provider::get()).getCursorPosition().getLine() + 1;
            const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();

            auto &evaluator = runtime.getInternals().evaluator;
            ui::TextEditor::Breakpoints breakpoints = m_textEditor.get(ImHexApi::Provider::get()).getBreakpoints();
            evaluator->setBreakpoints(breakpoints);

            if (breakpoints.contains(lineNumber))
                evaluator->removeBreakpoint(lineNumber);
            else
                evaluator->addBreakpoint(lineNumber);

            breakpoints = evaluator->getBreakpoints();
            m_textEditor.get(ImHexApi::Provider::get()).setBreakpoints(breakpoints);
        },  [] { return ImHexApi::Provider::isValid(); },
        this);

        /* Trigger Evaluation */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized,"hex.builtin.view.pattern_editor.menu.edit.run_pattern"_unlocalized }, ICON_VS_PLAY, 1800, Keys::F5 + AllowWhileTyping, [this] {
            auto &runtime = ContentRegistry::PatternLanguage::getRuntime();
            if (runtime.isRunning()) {
                m_breakpointHit = false;
                runtime.abort();
            }
            m_triggerAutoEvaluate = true;
        },  [] { return ImHexApi::Provider::isValid(); },
         this);

        /* Continue debugger */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized,"hex.builtin.view.pattern_editor.menu.edit.continue_debugger"_unlocalized }, ICON_VS_DEBUG_CONTINUE, 1850, SHIFT + Keys::F9 + AllowWhileTyping,  [this] {
            const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();
            if (runtime.isRunning())
                m_breakpointHit = false;
        },  [] { return ImHexApi::Provider::isValid(); },
         this);

        /* Step debugger */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized,"hex.builtin.view.pattern_editor.menu.edit.step_debugger"_unlocalized },ICON_VS_DEBUG_STEP_INTO, 1900, SHIFT + Keys::F7 + AllowWhileTyping,  [this] {
            const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();
            if (runtime.isRunning()) {
                runtime.getInternals().evaluator->pauseNextLine();
                m_breakpointHit = false;
            }
        },  [] { return ImHexApi::Provider::isValid(); },
        this);

        constexpr static std::array<std::pair<const char *, size_t>, 21>  Types = {{
           { "u8", 1 }, { "u16", 2 }, { "u24", 3 }, { "u32", 4 }, { "u48", 6 }, { "u64", 8 }, { "u96", 12 }, { "u128", 16 },
           { "s8", 1 }, { "s16", 2 }, { "s24", 3 }, { "s32", 4 }, { "s48", 6 }, { "s64", 8 }, { "s96", 12 }, { "s128", 16 },
           { "float", 4 }, { "double", 8 },
           { "bool", 1 }, { "char", 1 }, { "char16", 2 }
        }};

        /* Place pattern... */
        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.pattern_editor.menu.edit.place_pattern"_unlocalized }, ICON_VS_LIBRARY, 3000,
            [&, this] {
                if (menu::beginMenu("hex.builtin.view.pattern_editor.menu.edit.place_pattern.builtin"_lang)) {
                    if (menu::beginMenu("hex.builtin.view.pattern_editor.menu.edit.place_pattern.builtin.single"_lang)) {
                        for (const auto &[type, size] : Types) {
                            if (menu::menuItem(type))
                                appendVariable(type);
                        }
                        menu::endMenu();
                    }

                    if (menu::beginMenu("hex.builtin.view.pattern_editor.menu.edit.place_pattern.builtin.array"_lang)) {
                        for (const auto &[type, size] : Types) {
                            if (menu::menuItem(type))
                                appendArray(type, size);
                        }
                        menu::endMenu();
                    }

                    menu::endMenu();
                }

                const auto &types = m_editorRuntime->getInternals().parser->getTypes();
                const bool hasPlaceableTypes = std::ranges::any_of(types, [](const auto &type) { return !type.second->isTemplateType(); });

                if (menu::beginMenu("hex.builtin.view.pattern_editor.menu.edit.place_pattern.custom"_lang, hasPlaceableTypes)) {
                    const auto &selection = ImHexApi::HexEditor::getSelection();

                    for (const auto &[typeName, type] : types) {
                        if (type->isTemplateType())
                            continue;

                        createNestedMenu(wolv::util::splitString(typeName, "::"), [&, this] {
                            std::string variableName;
                            for (const char c : wolv::util::replaceStrings(typeName, "::", "_"))
                                variableName += static_cast<char>(std::tolower(c));
                            variableName += fmt::format("_at_0x{:02X}", selection->getStartAddress());

                            appendEditorText(fmt::format("{0} {1} @ 0x{2:02X};", typeName, variableName, selection->getStartAddress()));
                        });
                    }

                    menu::endMenu();
                }
            }, [this] {
                return ImHexApi::Provider::isValid() && ImHexApi::HexEditor::isSelectionValid() && m_runningParsers == 0;
            }, ContentRegistry::Views::getViewByName("hex.builtin.view.hex_editor.name"_unlocalized));
    }

    void ViewPatternEditor::registerHandlers() {
        ContentRegistry::FileTypeHandler::add({ ".hexpat", ".pat" }, [this](const std::fs::path &path) -> bool {
            if (!ImHexApi::Provider::isValid())
                return false;
            return this->loadPatternFile(path, ImHexApi::Provider::get(), true);
        }, ICON_VS_FILE_CODE);

        ImHexApi::HexEditor::addBackgroundHighlightingProvider([this](u64 address, const u8 *data, size_t size, bool) -> std::optional<color_t> {
            std::ignore = data;
            std::ignore = size;

            if (m_runningEvaluators != 0)
                return std::nullopt;

            const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();

            std::optional<ImColor> color;

            if (TRY_LOCK(ContentRegistry::PatternLanguage::getRuntimeLock())) {
                for (const auto &patternColor : runtime.getColorsAtAddress(address)) {
                    color = blendColors(color, patternColor);
                }
            }

            return color;
        });

        ImHexApi::HexEditor::addHoverHighlightProvider([this](const prv::Provider *, u64 address, size_t size) {
            std::set<Region> result;
            if (!m_parentHighlightingEnabled)
                return result;

            const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();

            const auto hoveredRegion = Region { .address=address, .size=size };
            for (const auto &pattern : runtime.getPatternsAtAddress(hoveredRegion.getStartAddress())) {
                if (pattern->getVisibility() == pl::ptrn::Visibility::Hidden || pattern->getVisibility() == pl::ptrn::Visibility::HighlightHidden)
                    continue;
                const pl::ptrn::Pattern * checkPattern = pattern;
                if (auto parent = checkPattern->getParent(); parent != nullptr)
                    checkPattern = parent;

                if (checkPattern->getVisibility() == pl::ptrn::Visibility::Hidden || checkPattern->getVisibility() == pl::ptrn::Visibility::HighlightHidden)
                    continue;

                result.emplace(checkPattern->getOffset(), checkPattern->getSize());
            }

            return result;
        });

        ImHexApi::HexEditor::addTooltipProvider([this](u64 address, const u8 *data, size_t size) {
            std::ignore = data;
            std::ignore = size;

            if (TRY_LOCK(ContentRegistry::PatternLanguage::getRuntimeLock())) {
                const auto &runtime = ContentRegistry::PatternLanguage::getRuntime();

                std::set<pl::ptrn::Pattern*> drawnPatterns;
                for (u64 offset = 0; offset < size; offset += 1) {
                    auto patterns = runtime.getPatternsAtAddress(address + offset);
                    if (!patterns.empty() && !std::ranges::all_of(patterns, [](const auto &pattern) { return pattern->getVisibility() == pl::ptrn::Visibility::Hidden || pattern->getVisibility() == pl::ptrn::Visibility::HighlightHidden; })) {
                        ImGui::BeginTooltip();

                        for (const auto &pattern : patterns) {
                            // Avoid drawing the same pattern multiple times
                            if (!drawnPatterns.insert(pattern).second)
                                continue;

                            auto visibility = pattern->getVisibility();
                            if (visibility == pl::ptrn::Visibility::Hidden || visibility == pl::ptrn::Visibility::HighlightHidden)
                                continue;

                            const auto tooltipColor = (pattern->getColor() & 0x00FF'FFFF) | 0x7000'0000;
                            ImGui::PushID(pattern);
                            if (ImGui::BeginTable("##tooltips", 1, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoClip)) {
                                ImGui::TableNextRow();
                                ImGui::TableNextColumn();

                                this->drawPatternTooltip(pattern);

                                ImGui::PushStyleColor(ImGuiCol_TableRowBg, tooltipColor);
                                ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, tooltipColor);
                                ImGui::EndTable();
                                ImGui::PopStyleColor(2);
                            }
                            ImGui::PopID();
                        }
                        ImGui::EndTooltip();
                    }
                }
            }
        });

        ShortcutManager::addShortcut(this, CTRL + SHIFT + Keys::C + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.match_case_toggle"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr) {
                ui::TextEditor::FindReplaceHandler *findReplaceHandler = editor->getFindReplaceHandler();
                findReplaceHandler->setMatchCase(!findReplaceHandler->getMatchCase());
            }
        });

        ShortcutManager::addShortcut(this, CTRL + SHIFT + Keys::R + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.regex_toggle"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr) {
                ui::TextEditor::FindReplaceHandler *findReplaceHandler = editor->getFindReplaceHandler();
                findReplaceHandler->setFindRegEx(!findReplaceHandler->getFindRegEx());
            }
        });

        ShortcutManager::addShortcut(this, CTRL + SHIFT + Keys::W + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.whole_word_toggle"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr) {
                ui::TextEditor::FindReplaceHandler *findReplaceHandler = editor->getFindReplaceHandler();
                findReplaceHandler->setWholeWord(!findReplaceHandler->getWholeWord());
            }
        });

        ShortcutManager::addShortcut(this, Keys::Delete + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.delete"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).deleteChar();
        });

        ShortcutManager::addShortcut(this, SHIFT + Keys::Right + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_right"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveRight(1, true, false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + SHIFT + Keys::Right + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_word_right"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveRight(1, true, true);
        });

        ShortcutManager::addShortcut(this, SHIFT + Keys::Left + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_left"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveLeft(1, true, false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + SHIFT + Keys::Left + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_word_left"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveLeft(1, true, true);
        });

        ShortcutManager::addShortcut(this, SHIFT + Keys::Up + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_up"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveUp(1, true);
        });

        ShortcutManager::addShortcut(this, SHIFT +Keys::PageUp + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_page_up"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveUp(editor->getPageSize(), true);
        });

        ShortcutManager::addShortcut(this, SHIFT + Keys::Down + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_down"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveDown(1, true);
        });

        ShortcutManager::addShortcut(this, SHIFT +Keys::PageDown + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_page_down"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveDown(editor->getPageSize(), true);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + SHIFT + Keys::Home + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_top"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveTop(true);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + SHIFT + Keys::End + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_bottom"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveBottom(true);
        });

        ShortcutManager::addShortcut(this, SHIFT + Keys::Home + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_home"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveHome(true);
        });

        ShortcutManager::addShortcut(this, SHIFT + Keys::End + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.select_end"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveEnd(true);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::Delete + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.delete_word_right"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).deleteWordRight();
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::Backspace + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.delete_word_left"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).deleteWordLeft();
        });

        ShortcutManager::addShortcut(this, Keys::Backspace + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.backspace"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).backspace();
        });

        ShortcutManager::addShortcut(this, SHIFT + Keys::Backspace + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.backspace_shifted"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).backspace();
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::Slash + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.toggle_comment"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).toggleLineComment();
        });

        ShortcutManager::addShortcut(this, Keys::Insert + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.toggle_insert"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).setOverwrite(!m_textEditor.get(ImHexApi::Provider::get()).isOverwrite());
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::Right + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_word_right"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveRight(1, false, true);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::T + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.swap_selection_end"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->swapSelectionEnds();
        });

        ShortcutManager::addShortcut(this, Keys::Right + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_right"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveRight(1, false, false);
        });

        ShortcutManager::addShortcut(this, ALT + Keys::Right + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_pixel_right"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveRight(-1, false, false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::Left + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_word_left"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveLeft(1, false, true);
        });

        ShortcutManager::addShortcut(this, Keys::Left + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_left"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveLeft(1, false, false);
        });

        ShortcutManager::addShortcut(this, ALT + Keys::Left + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_pixel_left"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveLeft(-1, false, false);
        });

        ShortcutManager::addShortcut(this, Keys::Up + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_up"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveUp(1, false);
        });

        ShortcutManager::addShortcut(this, ALT + Keys::Up + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_pixel_up"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveUp(-1, false);
        });

        ShortcutManager::addShortcut(this, Keys::PageUp + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_page_up"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveUp(editor->getPageSize(), false);
        });

        ShortcutManager::addShortcut(this, Keys::Down + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_down"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveDown(1, false);
        });

        ShortcutManager::addShortcut(this, ALT+ Keys::Down + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_pixel_down"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveDown(-1, false);
        });

        ShortcutManager::addShortcut(this, Keys::PageDown + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_page_down"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveDown(editor->getPageSize(), false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::Home + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_top"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveTop(false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::End + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_bottom"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveBottom(false);
        });

        ShortcutManager::addShortcut(this, Keys::Home + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_home"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveHome(false);
        });

        ShortcutManager::addShortcut(this, Keys::End + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_end"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveEnd(false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + SHIFT + Keys::M + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.move_matched_bracket"_unlocalized, [this] {
            if (auto editor = getEditorFromFocusedWindow(); editor != nullptr)
                editor->moveToMatchedDelimiter(false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD  + Keys::KeyPadAdd + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.code_fold_expand"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).codeFoldExpand();
        });

        ShortcutManager::addShortcut(this, CTRLCMD  + ALT + Keys::KeyPadAdd + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.code_fold_expand_recursively"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).codeFoldExpand(0,true,false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD  + SHIFT + Keys::KeyPadAdd + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.code_fold_expand_all"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).codeFoldExpand(0, false, true);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + Keys::KeyPadSubtract + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.code_fold_collapse"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).codeFoldCollapse();
        });

        ShortcutManager::addShortcut(this, CTRLCMD + ALT + Keys::KeyPadSubtract + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.code_fold_collapse_recursively"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).codeFoldCollapse(0, true, false);
        });

        ShortcutManager::addShortcut(this, CTRLCMD + SHIFT + Keys::KeyPadSubtract + AllowWhileTyping, "hex.builtin.view.pattern_editor.shortcut.code_fold_collapse_all"_unlocalized, [this] {
            if (m_focusedSubWindowName.contains(TextEditorView))
                m_textEditor.get(ImHexApi::Provider::get()).codeFoldCollapse(0, false, true);
        });

        // Generate pattern code report
        ContentRegistry::Reports::addReportProvider([this](prv::Provider *provider) -> std::string {
            const auto &patternCode = m_sourceCode.get(provider);

            if (wolv::util::trim(patternCode).empty())
                return "";

            std::string result;

            result += "## Pattern Code\n\n";
            result += "```cpp\n";
            result += patternCode;
            result += "\n```\n\n";

            return result;
        });

        ContentRegistry::MCP::registerTool(romfs::get("mcp/tools/execute_pattern_code.json").string(), [this](const nlohmann::json &data) -> nlohmann::json {
            auto provider = ImHexApi::Provider::get();

            auto sourceCode = data.at("source_code").get<std::string>();

            this->evaluatePattern(sourceCode, provider);

            // Wait until evaluation has finished
            while (m_runningEvaluators > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100ll));
            }

            auto lock = std::scoped_lock(ContentRegistry::PatternLanguage::getRuntimeLock());

            int evaluationResult = m_lastEvaluationResult.load();

            nlohmann::json result = {
                { "handle", provider->getID() },
                { "result_code", evaluationResult }
            };
            return mcp::StructuredContent {
                .text = result.dump(),
                .data = result
            };
        });

        ContentRegistry::MCP::registerTool(romfs::get("mcp/tools/get_pattern_console_content.json").string(), [this](const nlohmann::json &data) -> nlohmann::json {
            std::ignore = data;

            auto provider = ImHexApi::Provider::get();

            // Wait until evaluation has finished
            while (m_runningEvaluators > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100ll));
            }

            auto lock = std::scoped_lock(ContentRegistry::PatternLanguage::getRuntimeLock());

            auto consoleOutput = m_console.get(provider);

            nlohmann::json result = {
                { "handle", provider->getID() },
                { "content", wolv::util::combineStrings(consoleOutput, "\n") }
            };
            return mcp::StructuredContent {
                .text = result.dump(),
                .data = result
            };
        });

        ContentRegistry::MCP::registerTool(romfs::get("mcp/tools/get_patterns.json").string(), [this](const nlohmann::json &data) -> nlohmann::json {
            std::ignore = data;

            auto provider = ImHexApi::Provider::get();

            // Wait until evaluation has finished
            while (m_runningEvaluators > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100ll));
            }

            auto lock = std::scoped_lock(ContentRegistry::PatternLanguage::getRuntimeLock());

            pl::gen::fmt::FormatterJson formatter;
            auto formattedPatterns = formatter.format(ContentRegistry::PatternLanguage::getRuntime());

            nlohmann::json result = {
                { "handle", provider->getID() },
                { "patterns", nlohmann::json::parse(std::string(formattedPatterns.begin(), formattedPatterns.end())) }
            };
            return mcp::StructuredContent {
                .text = result.dump(),
                .data = result
            };
        });
    }

    void ViewPatternEditor::readPatternNames(const std::vector<std::fs::path> &paths) {
        std::vector<std::fs::path> unnamedPaths;
        {
            std::scoped_lock lock(m_patternNamesMutex);
            std::ranges::copy_if(paths, std::back_inserter(unnamedPaths), [this](const auto &path) {
                return !m_patternNames.contains(path);
            });
        }

        if (unnamedPaths.empty())
            return;

        const auto taskCount = std::max<size_t>(std::thread::hardware_concurrency(), 1);
        const auto chunkSize = (unnamedPaths.size() + taskCount - 1) / taskCount;
        // Not std::views::chunk, because libc++ does not have it yet.
        for (size_t start = 0; start < unnamedPaths.size(); start += chunkSize) {
            const auto first = unnamedPaths.begin() + std::ptrdiff_t(start);
            const auto last = unnamedPaths.begin() + std::ptrdiff_t(std::min(start + chunkSize, unnamedPaths.size()));

            TaskManager::createBackgroundTask("Parsing pattern names", [this, chunkPaths = std::vector(first, last)](Task &task) {
                // Reading the pragmas only runs the lexer, so the runtime needs no provider.
                pl::PatternLanguage runtime;

                for (const auto &path : chunkPaths) {
                    task.update();

                    wolv::io::File file(path, wolv::io::File::Mode::Read);
                    const auto pragmaValues = runtime.getPragmaValues(file.readString());

                    auto name = wolv::util::toUTF8String(path.filename());
                    if (auto it = pragmaValues.find("description"); it != pragmaValues.end() && !it->second.empty())
                        name = fmt::format("{} ({})", it->second, name);

                    std::scoped_lock lock(m_patternNamesMutex);
                    m_patternNames[path] = std::move(name);
                }
            });
        }
    }

    void ViewPatternEditor::openPatternFile(bool trackFile) {
        auto provider = ImHexApi::Provider::get();
        if (provider == nullptr)
            return;
        const auto basePaths = paths::Patterns.read();
        std::vector<std::fs::path> paths;

        for (const auto &imhexPath : basePaths) {
            if (!wolv::io::fs::exists(imhexPath)) continue;

            std::error_code error;
            for (auto &entry : std::fs::recursive_directory_iterator(imhexPath, error)) {
                if (entry.is_regular_file() && (entry.path().extension() == ".hexpat" || entry.path().extension() == ".pat"))
                    paths.push_back(entry.path());
            }
        }

        this->readPatternNames(paths);

        ui::PopupNamedFileChooser::open(
            basePaths, paths, std::vector<hex::fs::ItemFilter>{ { "Pattern File", "hexpat" }, { "Pattern Import File", "pat" } }, false,
            [this](const std::fs::path &path, const std::fs::path &adjustedPath) -> std::string {
                std::scoped_lock lock(m_patternNamesMutex);

                if (auto it = m_patternNames.find(path); it != m_patternNames.end()) {
                    return it->second;
                }

                return wolv::util::toUTF8String(adjustedPath.filename());
            },
            [this, provider, trackFile](const std::fs::path &path) {
                this->loadPatternFile(path, provider, trackFile);
                AchievementManager::unlockAchievement("hex.builtin.achievement.patterns"_unlocalized, "hex.builtin.achievement.patterns.load_existing.name"_unlocalized);
            }
        );
    }

    void ViewPatternEditor::savePatternAsNewFile(bool trackFile) {
        auto provider = ImHexApi::Provider::get();
        if (provider == nullptr)
            return;
        fs::openFileBrowser(
            fs::DialogMode::Save, { {"Pattern File", "hexpat"}, {"Pattern Import File", "pat"} },
            [this, provider, trackFile](const auto &path) {
                wolv::io::File file(path, wolv::io::File::Mode::Create);
                if (!file.isValid())
                    return;

                file.writeString(m_textEditor.get(provider).getText());
                file.flush();
                if (trackFile)
                    std::ignore = m_sourceCode.bind(provider, path);
            }
        );
    }

    void ViewPatternEditor::savePatternToCurrentFile(bool trackFile) {
        auto provider = ImHexApi::Provider::get();
        if (provider == nullptr)
            return;
        if (trackFile && m_sourceCode.getBinding(provider).has_value()) {
            std::ignore = m_sourceCode.flush(provider);
            return;
        }
        savePatternAsNewFile(trackFile);
    }

    void ViewPatternEditor::drawHelpText() {
        ImGuiExt::TextFormattedWrapped("This is the Pattern Editor view which is used to write and edit pattern matching code to analyze the loaded data. For more information on how to write pattern code, please refer to the official documentation and check out the existing patterns included with ImHex.");
        ImGui::NewLine();
        ImGuiExt::TextFormattedWrapped("This view works in close conjunction with the Hex Editor view and the Pattern Data view. When you finished writing your code, click on the Play button at the bottom of the view or press {} to evaluate the pattern.",
            ShortcutManager::getShortcutByName({ "hex.builtin.menu.edit"_unlocalized ,"hex.builtin.view.pattern_editor.menu.edit.run_pattern"_unlocalized }).toString()
        );
        ImGuiExt::TextFormattedWrapped("This will execute your code, output any log messages to the console window below and create a pattern tree that gets displayed in the Pattern Data view and highlights matching regions in the Hex Editor view.");
    }

    ui::TextEditor *ViewPatternEditor::getTextEditor() {
        auto provider = ImHexApi::Provider::get();
        if (provider == nullptr)
            return nullptr;

        return &m_textEditor.get(provider);
    }

}
