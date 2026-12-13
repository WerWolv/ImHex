#include "content/views/view_highlight_rules.hpp"

#include <hex/api/content_registry/user_interface.hpp>
#include <hex/api/content_registry/views.hpp>
#include <hex/api/events/events_provider.hpp>
#include <hex/api/events/events_interaction.hpp>

#include <fonts/vscode_icons.hpp>
#include <imgui_internal.h>
#include <wolv/utils/guards.hpp>
#include <nlohmann/json.hpp>


namespace hex::plugin::builtin {

    wolv::math_eval::MathEvaluator<i128> ViewHighlightRules::Rule::Expression::s_evaluator;

    ViewHighlightRules::Rule::Rule(std::string name) : name(std::move(name)) { }

    ViewHighlightRules::Rule::Rule(Rule &&other) noexcept {
        this->name = std::move(other.name);
        this->expressions = std::move(other.expressions);
        this->enabled = other.enabled;

        // Set the parent rule to the new rule for all expressions
        for (auto &expression : this->expressions)
            expression.parentRule = this;
    }

    ViewHighlightRules::Rule& ViewHighlightRules::Rule::operator=(Rule &&other) noexcept {
        this->name = std::move(other.name);
        this->expressions = std::move(other.expressions);
        this->enabled = other.enabled;

        // Set the parent rule to the new rule for all expressions
        for (auto &expression : this->expressions)
            expression.parentRule = this;

        return *this;
    }

    void ViewHighlightRules::Rule::addExpression(Expression &&expression) {
        // Add the expression to the list and set the parent rule
        expression.parentRule = this;
        this->expressions.emplace_back(std::move(expression));
    }

    ViewHighlightRules::Rule::Expression::Expression(std::string mathExpression, std::array<float, 3> color) : mathExpression(std::move(mathExpression)), color(color) {
        // Create a new highlight provider function for this expression
        this->addHighlight();
    }

    ViewHighlightRules::Rule::Expression::~Expression() {
        // If there was a highlight, remove it
        if (this->highlightId > 0)
            ImHexApi::HexEditor::removeForegroundHighlightingProvider(this->highlightId);
    }

    ViewHighlightRules::Rule::Expression::Expression(Expression &&other) noexcept : mathExpression(std::move(other.mathExpression)), color(other.color), parentRule(other.parentRule) {
        // Remove the highlight from the other expression and add a new one for this one
        // This is necessary as the highlight provider function holds a reference to the expression
        // so to avoid dangling references, we need to destroy the old one before the expression itself
        // is deconstructed
        other.removeHighlight();
        this->addHighlight();
    }

    ViewHighlightRules::Rule::Expression& ViewHighlightRules::Rule::Expression::operator=(Expression &&other) noexcept {
        this->mathExpression = std::move(other.mathExpression);
        this->color = other.color;
        this->parentRule = other.parentRule;

        // Remove the highlight from the other expression and add a new one for this one
        other.removeHighlight();
        this->addHighlight();

        return *this;
    }

    void ViewHighlightRules::Rule::Expression::addHighlight() {
        this->highlightId = ImHexApi::HexEditor::addForegroundHighlightingProvider([this](u64 offset, const u8 *buffer, size_t size, bool) -> std::optional<color_t>{
            // If the rule containing this expression is disabled, don't highlight anything
            if (!this->parentRule->enabled)
                return std::nullopt;

            // If the expression is empty, don't highlight anything
            if (this->mathExpression.empty())
                return std::nullopt;

            // Load the bytes that are being highlighted into a variable
            u64 value = 0;
            std::memcpy(&value, buffer, std::min(sizeof(value), size));

            // Add the value and offset variables to the evaluator
            s_evaluator.setVariable("value", value);
            s_evaluator.setVariable("offset", offset);

            // Evaluate the expression
            auto result = s_evaluator.evaluate(this->mathExpression);

            // If the evaluator has returned a value and it's not 0, return the selected color
            if (result.has_value() && result.value() != 0)
                return ImGui::ColorConvertFloat4ToU32(ImVec4(this->color[0], this->color[1], this->color[2], 1.0F));
            else
                return std::nullopt;
        });
    }

    void ViewHighlightRules::Rule::Expression::removeHighlight() {
        ImHexApi::HexEditor::removeForegroundHighlightingProvider(this->highlightId);
        this->highlightId = 0;
    }


    ViewHighlightRules::ViewHighlightRules()
        : View::Floating("hex.builtin.view.highlight_rules.name"_unlocalized, ICON_VS_TAG),
          m_rules({
              .typeId = "hex.builtin.highlight-rules",
              .displayName = "hex.builtin.view.highlight_rules.name"_unlocalized,
              .displayIcon = ICON_VS_TAG,
              .extensions = { { "Highlight Rules File", "hexhl" } },
              .encode = &ViewHighlightRules::encodeRules,
              .decode = &ViewHighlightRules::decodeRules,
              .open = [this](prv::Provider *) { this->bringToFront(); }
          }) {
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.edit"_unlocalized, "hex.builtin.view.highlight_rules.menu.edit.rules"_unlocalized }, ICON_VS_TAG, 1950, Shortcut::None, [&, this] {
            this->getWindowOpenState() = true;
        }, ImHexApi::Provider::isValid,
        ContentRegistry::Views::getViewByName("hex.builtin.view.hex_editor.name"_unlocalized));

        m_rules.setChangedCallback([this](prv::Provider *provider) {
            auto &selectedRule = m_selectedRule.get(provider);
            const auto &rules = m_rules.get(provider);
            if (selectedRule.has_value() && *selectedRule >= rules.size())
                selectedRule.reset();

            EventHighlightingChanged::post();
        });

        EventProviderOpened::subscribe(this, [this](prv::Provider *provider) {
            m_selectedRule.get(provider).reset();
        });
    }

    ViewHighlightRules::~ViewHighlightRules() {
        EventProviderOpened::unsubscribe(this);
    }

    FileBackedProviderData<ViewHighlightRules::Rules>::SerializedData ViewHighlightRules::encodeRules(const Rules &rules) {
        nlohmann::json result = nlohmann::json::array();
        for (const auto &rule : rules) {
            nlohmann::json content = {
                { "name", rule.name },
                { "enabled", rule.enabled },
                { "expressions", nlohmann::json::array() }
            };

            for (const auto &expression : rule.expressions) {
                content["expressions"].push_back({
                    { "mathExpression", expression.mathExpression },
                    { "color", expression.color }
                });
            }

            result.push_back(std::move(content));
        }

        const auto data = result.dump(4);
        return { data.begin(), data.end() };
    }

    std::optional<ViewHighlightRules::Rules> ViewHighlightRules::decodeRules(std::span<const u8> data) {
        try {
            const auto json = nlohmann::json::parse(data.begin(), data.end());
            if (!json.is_array())
                return std::nullopt;

            Rules rules;
            for (const auto &entry : json) {
                Rule rule(entry.at("name").get<std::string>());
                rule.enabled = entry.at("enabled").get<bool>();

                for (const auto &expression : entry.at("expressions")) {
                    rule.addExpression(Rule::Expression(
                        expression.at("mathExpression").get<std::string>(),
                        expression.at("color").get<std::array<float, 3>>()
                    ));
                }

                rules.emplace_back(std::move(rule));
            }

            return rules;
        } catch (const std::exception &) {
            return std::nullopt;
        }
    }

    void ViewHighlightRules::drawRulesList() {
        // Draw a table containing all the existing highlighting rules
        if (ImGui::BeginTable("RulesList", 2, ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY, ImGui::GetContentRegionAvail() - ImVec2(0, ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y))) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1);
            ImGui::TableSetupColumn("Enabled", ImGuiTableColumnFlags_WidthFixed, 15_scaled);

            size_t index = 0;
            for (auto it = m_rules->begin(); it != m_rules->end(); ++it, ++index) {
                auto &rule = *it;

                ImGui::TableNextRow();
                ImGui::TableNextColumn();

                // Add a selectable for each rule to be able to switch between them
                ImGui::PushID(&rule);
                ImGui::BeginDisabled(!rule.enabled);
                if (ImGui::Selectable(rule.name.c_str(), m_selectedRule.get() == index, ImGuiSelectableFlags_SpanAvailWidth)) {
                    m_selectedRule.get() = index;
                }
                ImGui::EndDisabled();

                if (m_selectedRule.get() == index && !rule.enabled)
                    m_selectedRule.get().reset();

                // Draw enabled checkbox
                ImGui::TableNextColumn();
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2());
                if (ImGui::Checkbox("##enabled", &rule.enabled)) {
                    m_rules.markChanged();
                    EventHighlightingChanged::post();
                }
                ImGui::PopStyleVar();

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        // Draw button to add a new rule
        if (ImGuiExt::DimmedIconButton(ICON_VS_ADD, ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
            m_rules->emplace_back("hex.builtin.view.highlight_rules.new_rule"_lang);
            m_rules.markChanged();

            if (!m_selectedRule->has_value())
                m_selectedRule.get() = 0;
        }


        ImGui::SameLine();

        // Draw button to remove the selected rule
        ImGui::BeginDisabled(!m_selectedRule->has_value());
        if (ImGuiExt::DimmedIconButton(ICON_VS_REMOVE, ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
            auto &selectedRule = m_selectedRule.get();
            if (selectedRule.has_value() && *selectedRule < m_rules->size()) {
                m_rules->erase(std::next(m_rules->begin(), *selectedRule));
                m_rules.markChanged();
                if (*selectedRule >= m_rules->size())
                    selectedRule.reset();
            }
        }
        ImGui::EndDisabled();
    }


    void ViewHighlightRules::drawRulesConfig() {
        if (ImGuiExt::BeginSubWindow("hex.builtin.view.highlight_rules.config"_lang, nullptr, ImGui::GetContentRegionAvail())) {
            const auto &selectedRule = m_selectedRule.get();
            if (selectedRule.has_value() && *selectedRule < m_rules->size()) {
                auto rule = std::next(m_rules->begin(), *selectedRule);

                // Draw text input field for the rule name
                ImGui::PushItemWidth(-1);
                if (ImGui::InputTextWithHint("##name", "Name", rule->name))
                    m_rules.markChanged();
                ImGui::PopItemWidth();

                // Draw a table containing all the expressions for the selected rule
                ImGui::PushID(&*rule);
                ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2());
                if (ImGui::BeginTable("Expressions", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY, ImGui::GetContentRegionAvail() - ImVec2(0, ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y))) {
                    ImGui::TableSetupColumn("Color", ImGuiTableColumnFlags_WidthFixed, 19_scaled);
                    ImGui::TableSetupColumn("Expression", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("##Remove", ImGuiTableColumnFlags_WidthFixed, 19_scaled);

                    for (auto it = rule->expressions.begin(); it != rule->expressions.end(); ++it) {
                        auto &expression = *it;

                        bool updateHighlight = false;
                        ImGui::PushID(&expression);
                        ON_SCOPE_EXIT { ImGui::PopID(); };

                        ImGui::TableNextRow();

                        // Draw color picker
                        ImGui::TableNextColumn();
                        updateHighlight = ImGui::ColorEdit3("##color", expression.color.data(), ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoBorder) || updateHighlight;

                        // Draw math expression input field
                        ImGui::TableNextColumn();
                        ImGui::PushItemWidth(-1);
                        updateHighlight = ImGui::InputTextWithHint("##expression", "hex.builtin.view.highlight_rules.expression"_lang, expression.mathExpression) || updateHighlight;
                        ImGui::PopItemWidth();

                        // Draw a button to remove the expression
                        ImGui::TableNextColumn();
                        if (ImGuiExt::DimmedIconButton(ICON_VS_REMOVE, ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
                            rule->expressions.erase(it);
                            m_rules.markChanged();
                            break;
                        }

                        // If any of the inputs have changed, update the highlight
                        if (updateHighlight) {
                            m_rules.markChanged();
                            EventHighlightingChanged::post();
                        }
                    }

                    ImGui::EndTable();
                }
                ImGui::PopStyleVar();

                // Draw button to add a new expression
                if (ImGuiExt::DimmedIconButton(ICON_VS_ADD, ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
                    rule->addExpression(Rule::Expression("", {}));
                    m_rules.markChanged();
                }

                ImGui::SameLine();

                // Draw help info for the expressions
                ImGuiExt::HelpHover("hex.builtin.view.highlight_rules.help_text"_lang, ICON_VS_INFO);

                ImGui::PopID();
            } else {
                ImGuiExt::TextFormattedCentered("hex.builtin.view.highlight_rules.no_rule"_lang);
            }

        }
        ImGuiExt::EndSubWindow();
    }


    void ViewHighlightRules::drawContent() {
        if (ImGui::BeginTable("Layout", 2)) {
            ImGui::TableSetupColumn("##left", ImGuiTableColumnFlags_WidthStretch, 0.33F);
            ImGui::TableSetupColumn("##right", ImGuiTableColumnFlags_WidthStretch, 0.66F);

            ImGui::TableNextRow();

            // Draw rules list
            ImGui::TableNextColumn();
            this->drawRulesList();

            // Draw rules config
            ImGui::TableNextColumn();
            this->drawRulesConfig();

            ImGui::EndTable();
        }
    }

    void ViewHighlightRules::drawHelpText() {
        ImGuiExt::TextFormattedWrapped("This view allows you to create custom highlighting rules based on mathematical expressions. Each rule can contain multiple expressions, each defining a color and a mathematical condition. When the condition evaluates to true for a given byte or range of bytes, those bytes's text will be highlighted with the specified color in the hex editor.\n\n"
                                      "You can use the following variables in your expressions:\n"
                                      "- 'value': The byte value at the current offset.\n"
                                      "- 'offset': The current byte offset within the data source.\n\n"
                                      "Examples of expressions:\n"
                                      "- 'value == 0x90' : Highlights all x86 NOP instructions (0x90).\n"
                                      "- 'value >= 0x41 && value <= 0x5A' : Highlights all uppercase ASCII letters.");
    }
}
