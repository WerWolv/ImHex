#pragma once

#include <hex/ui/popup.hpp>

#include <hex/providers/provider.hpp>

#include <functional>
#include <vector>

namespace hex::plugin::builtin {

    class PopupUnsavedChanges : public Popup<PopupUnsavedChanges> {
    public:
        PopupUnsavedChanges(std::vector<prv::Provider *> providers,
                            std::function<bool()> saveDataFunction,
                            std::function<void()> discardFunction, std::function<void()> cancelFunction);
        ~PopupUnsavedChanges() override;

        [[nodiscard]] static bool isOpen();

        void drawContent() override;
        [[nodiscard]] ImGuiWindowFlags getFlags() const override;
        [[nodiscard]] ImVec2 getMinSize() const override;
        [[nodiscard]] ImVec2 getMaxSize() const override;

    private:
        inline static size_t s_instanceCount = 0;
        std::vector<prv::Provider *> m_providers;
        std::function<bool()> m_saveDataFunction;
        std::function<void()> m_discardFunction, m_cancelFunction;
    };

}
