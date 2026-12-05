#include "content/popups/popup_unsaved_changes.hpp"

#include <fonts/vscode_icons.hpp>
#include <hex/api/imhex_api/system.hpp>
#include <hex/helpers/scaling.hpp>

namespace hex::plugin::builtin {

    PopupUnsavedChanges::PopupUnsavedChanges(std::vector<prv::Provider *> providers,
                        std::function<bool()> saveDataFunction,
                        std::function<void()> discardFunction, std::function<void()> cancelFunction)
            : hex::Popup<PopupUnsavedChanges>("hex.ui.common.question"_unlocalized, ICON_VS_SAVE_AS, false),
              m_providers(std::move(providers)), m_saveDataFunction(std::move(saveDataFunction)),
              m_discardFunction(std::move(discardFunction)), m_cancelFunction(std::move(cancelFunction)) {
        ++s_instanceCount;
    }

    PopupUnsavedChanges::~PopupUnsavedChanges() {
        --s_instanceCount;
    }

    bool PopupUnsavedChanges::isOpen() {
        return s_instanceCount != 0;
    }

    void PopupUnsavedChanges::drawContent() {
        ImGuiExt::TextFormattedWrapped("{}", "hex.builtin.popup.unsaved_changes.binary_only"_lang.get());
        ImGui::NewLine();
        for (const auto *provider : m_providers) {
            ImGui::BulletText("%s", provider->getName().c_str());
            if (const auto *picker = dynamic_cast<const prv::IProviderFilePicker *>(provider); picker != nullptr)
                ImGui::TextDisabled("%s", picker->getPickedPath().string().c_str());
        }
        ImGui::Separator();
        const auto width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        if (ImGuiExt::DimmedButton("hex.builtin.popup.unsaved_changes.save_binary"_lang, ImVec2(width, 0))) {
            if (m_saveDataFunction())
                this->close();
        }
        ImGui::SameLine();
        if (ImGuiExt::DimmedButton("hex.builtin.popup.unsaved_changes.discard_binary"_lang, ImVec2(width, 0))) {
            m_discardFunction();
            this->close();
        }
        ImGui::SameLine();
        if (ImGuiExt::DimmedButton("hex.ui.common.cancel"_lang, ImVec2(width, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_cancelFunction();
            this->close();
        }
        ImGui::SetWindowPos((ImHexApi::System::getMainWindowSize() - ImGui::GetWindowSize()) / 2, ImGuiCond_Appearing);
    }

    ImGuiWindowFlags PopupUnsavedChanges::getFlags() const {
        return ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    }

    ImVec2 PopupUnsavedChanges::getMinSize() const { return scaled({ 600, 100 }); }
    ImVec2 PopupUnsavedChanges::getMaxSize() const { return scaled({ 800, 600 }); }

}
