#include "ui_test_helpers.hpp"

#include <hex/api/content_registry/views.hpp>
#include <hex/ui/view.hpp>

#include <fonts/tabler_icons.hpp>
#include <fonts/vscode_icons.hpp>
#include <imgui_internal.h>

namespace hex::plugin::builtin {

    using namespace ui_test;

    IMGUI_TEST_SEQUENCE("Hex Editor", "Change base address and preserve selection", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-address.bin", { 0x11, 0x22, 0x33 });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr);

        // Rebasing should retain the selected byte and the underlying data.
        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-1", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000);
        IM_CHECK(hasBytes(*provider, { 0x11, 0x22, 0x33 }));
        const auto selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1001 && selection->getSize() == 1);

        // Resetting the base should move the selection back to its original offset.
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("0");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0);
        const auto resetSelection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(resetSelection.has_value() && resetSelection->getStartAddress() == 1 && resetSelection->getSize() == 1);
        IM_CHECK(hasBytes(*provider, { 0x11, 0x22, 0x33 }));

        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Validate base address range", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-range.bin", { 0x11, 0x22, 0x33 });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr);

        // A three-byte file cannot start at an address with fewer than three slots remaining.
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("FFFFFFFFFFFFFFFE");
        auto set = ctx->ItemInfo("hex.ui.common.set"_lang.get());
        IM_CHECK(set.ID != 0 && (set.ItemFlags & ImGuiItemFlags_Disabled));
        IM_CHECK(provider->getBaseAddress() == 0);

        // The last valid base includes the maximum address as its final byte.
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("FFFFFFFFFFFFFFFD");
        set = ctx->ItemInfo("hex.ui.common.set"_lang.get());
        IM_CHECK(set.ID != 0 && !(set.ItemFlags & ImGuiItemFlags_Disabled));
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0xFFFFFFFFFFFFFFFDULL);
        IM_CHECK(hasBytes(*provider, { 0x11, 0x22, 0x33 }));

        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Set the address of a selected byte", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("byte-address.bin", { 0x11, 0x22, 0x33 });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr);

        // A multi-byte selection cannot be anchored to a single byte address.
        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-0", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        ctx->KeyDown(ImGuiMod_Shift);
        ctx->ItemClick("**/hex-byte-1", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        ctx->KeyUp(ImGuiMod_Shift);
        const auto multiSelection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(multiSelection.has_value() && multiSelection->getStartAddress() == 0 && multiSelection->getSize() == 2);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        const auto anchor = ctx->ItemInfo(ICON_TA_ANCHOR_OFF);
        IM_CHECK(anchor.ID != 0 && (anchor.ItemFlags & ImGuiItemFlags_Disabled));
        ctx->ItemClick("hex.ui.common.cancel"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0);

        // Anchor the second byte to an address, deriving the base from its offset.
        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-1", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick(ICON_TA_ANCHOR_OFF);
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("0");
        auto set = ctx->ItemInfo("hex.ui.common.set"_lang.get());
        IM_CHECK(set.ID != 0 && (set.ItemFlags & ImGuiItemFlags_Disabled));
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0xFFF);
        const auto selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1000 && selection->getSize() == 1);
        IM_CHECK(hasBytes(*provider, { 0x11, 0x22, 0x33 }));

        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Insert undo and redo with a base address", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const std::vector<u8> original = { 0x11, 0x22, 0x33 };
        const auto path = files.create("base-insert.bin", original);
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr && provider->isResizable());

        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-1", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("7");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 7);

        // Insert at the rebased middle byte, then repeatedly exercise the undo stack.
        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-8", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.insert"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.insert");
        ctx->ItemClick("hex.ui.common.size"_lang.get());
        ctx->KeyCharsReplace("1");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        const std::vector<u8> inserted = { 0x11, 0x00, 0x22, 0x33 };
        IM_CHECK(hasBytes(*provider, inserted));
        for (int i = 0; i < 2; ++i) {
            clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.undo"_lang);
            IM_CHECK(hasBytes(*provider, original));
            clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.redo"_lang);
            IM_CHECK(hasBytes(*provider, inserted));
        }

        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.save"_lang);
        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        wolv::io::File saved(path, wolv::io::File::Mode::Read);
        IM_CHECK(saved.isValid() && saved.readVector() == inserted);
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Overwrite with a base address", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-edit.bin", { 0x11, 0x22, 0x33 });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr && provider->isResizable() && provider->isWritable());

        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000);

        // The undo snapshot must capture the underlying byte while the overlay is active.
        auto *overlay = provider->newOverlay();
        overlay->setAddress(0x1001);
        overlay->getData() = { 0xFF };
        IM_CHECK(hasBytes(*provider, { 0x11, 0xFF, 0x33 }));

        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemDoubleClick("**/hex-byte-1001", ImGuiTestOpFlags_NoCheckHoveredId);
        ctx->KeyChars("A5");
        provider->deleteOverlay(overlay);
        IM_CHECK(hasBytes(*provider, { 0x11, 0xA5, 0x33 }));
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.undo"_lang);
        IM_CHECK(hasBytes(*provider, { 0x11, 0x22, 0x33 }));
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.redo"_lang);
        IM_CHECK(hasBytes(*provider, { 0x11, 0xA5, 0x33 }));
        IM_CHECK(provider->isDataDirty());

        // Finish the editor's auto-advanced byte edit before saving.
        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-1000", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.save"_lang);
        IM_CHECK(!provider->isDataDirty());
        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        wolv::io::File saved(path, wolv::io::File::Mode::Read);
        IM_CHECK(saved.isValid() && saved.readVector() == std::vector<u8>({ 0x11, 0xA5, 0x33 }));
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Undo and redo an edit after rebasing", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const std::vector<u8> original = { 0x11, 0x22, 0x33 };
        const std::vector<u8> edited = { 0x11, 0xA5, 0x33 };
        const auto path = files.create("rebase-after-edit.bin", original);
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr && provider->isWritable());
        IM_CHECK(provider->getBaseAddress() == 0);

        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemDoubleClick("**/hex-byte-1", ImGuiTestOpFlags_NoCheckHoveredId);
        ctx->KeyChars("A5");
        IM_CHECK(hasBytes(*provider, edited));

        // End the auto-advanced edit before changing the displayed addresses.
        ctx->ItemClick("**/hex-byte-0", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000);
        IM_CHECK(hasBytes(*provider, edited));

        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.undo"_lang);
        IM_CHECK(hasBytes(*provider, original));
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.redo"_lang);
        IM_CHECK(hasBytes(*provider, edited));

        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.save"_lang);
        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Remove with a base address", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-remove.bin", { 0x11, 0x22, 0x33 });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr && provider->isResizable());
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000);

        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-1001", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.remove"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.remove");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(hasBytes(*provider, { 0x11, 0x33 }));
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.undo"_lang);
        IM_CHECK(hasBytes(*provider, { 0x11, 0x22, 0x33 }));
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.redo"_lang);
        IM_CHECK(hasBytes(*provider, { 0x11, 0x33 }));
        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.save"_lang);
        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        wolv::io::File saved(path, wolv::io::File::Mode::Read);
        IM_CHECK(saved.isValid() && saved.readVector() == std::vector<u8>({ 0x11, 0x33 }));
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Go to addresses with a base address", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-goto.bin", { 0x11, 0x22, 0x33 });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000);

        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.goto"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.file.goto");
        ctx->ItemClick("**/##input");
        ctx->KeyCharsReplace("0xFFF");
        auto button = ctx->ItemInfo(fmt::format("**/{} 0x00000FFF", "hex.builtin.view.hex_editor.menu.file.goto"_lang).c_str());
        IM_CHECK(button.ID != 0 && (button.ItemFlags & ImGuiItemFlags_Disabled));
        ctx->ItemClick("**/##input");
        ctx->KeyCharsReplace("0x1003");
        button = ctx->ItemInfo(fmt::format("**/{} 0x00001003", "hex.builtin.view.hex_editor.menu.file.goto"_lang).c_str());
        IM_CHECK(button.ID != 0 && (button.ItemFlags & ImGuiItemFlags_Disabled));
        ctx->ItemClick("**/##input");
        ctx->KeyCharsReplace("0x1000");
        ctx->ItemClick(fmt::format("**/{} 0x00001000", "hex.builtin.view.hex_editor.menu.file.goto"_lang).c_str());
        auto selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1000 && selection->getSize() == 1);

        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.goto"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.file.goto");
        ctx->ItemClick("**/##input");
        ctx->KeyCharsReplace("0x1002");
        ctx->ItemClick(fmt::format("**/{} 0x00001002", "hex.builtin.view.hex_editor.menu.file.goto"_lang).c_str());
        selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1002 && selection->getSize() == 1);
        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Reject out of range go to on Enter", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-goto-invalid.bin", { 0x11, 0x22, 0x33 });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr);
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-1001", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);

        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.goto"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.file.goto");
        ctx->ItemClick("**/##input");
        ctx->KeyCharsReplace("0x1003");
        const auto button = ctx->ItemInfo(fmt::format("**/{} 0x00001003", "hex.builtin.view.hex_editor.menu.file.goto"_lang).c_str());
        IM_CHECK(button.ID != 0 && (button.ItemFlags & ImGuiItemFlags_Disabled));
        ctx->KeyPress(ImGuiKey_Enter);
        const auto selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1001 && selection->getSize() == 1);
        IM_CHECK(ctx->ItemExists("**/##input"));
        ctx->ItemClick("**/##input");
        ctx->KeyCharsReplace("0x1002");
        ctx->KeyPress(ImGuiKey_Enter);
        const auto validSelection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(validSelection.has_value() && validSelection->getStartAddress() == 0x1002 && validSelection->getSize() == 1);
        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
    };

    IMGUI_TEST_SEQUENCE("Hex Editor", "Resize an empty file with a base address", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-empty.bin", {});
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr && provider->isResizable() && provider->getActualSize() == 0);

        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        const auto anchor = ctx->ItemInfo(ICON_TA_ANCHOR_OFF);
        IM_CHECK(anchor.ID != 0 && (anchor.ItemFlags & ImGuiItemFlags_Disabled));
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000 && provider->getActualSize() == 0);

        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.resize"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.resize");
        ctx->ItemClick("##resize");
        ctx->KeyCharsReplace("1");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000 && hasBytes(*provider, { 0x00 }));
        ctx->SetRef("###hex.builtin.view.hex_editor.name");
        ctx->ItemClick("**/hex-byte-1000", ImGuiMouseButton_Left, ImGuiTestOpFlags_NoCheckHoveredId);
        const auto selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1000 && selection->getSize() == 1);
        clickMenu(ctx, "hex.builtin.menu.file"_lang, "hex.builtin.view.hex_editor.menu.file.save"_lang);
        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        wolv::io::File saved(path, wolv::io::File::Mode::Read);
        IM_CHECK(saved.isValid() && saved.readVector() == std::vector<u8>({ 0x00 }));
    };

    IMGUI_TEST_SEQUENCE("Find", "Search at both ends of a rebased file", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const auto path = files.create("base-search.bin", { 'a', 'b', 'c', 0, 'a', 'b', 'c' });
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr);

        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000);

        auto *view = ContentRegistry::Views::getViewByName("hex.builtin.view.find.name"_unlocalized);
        view->getWindowOpenState() = true;
        ctx->Yield(3);
        ctx->WindowFocus("//###hex.builtin.view.find.name");
        ctx->Yield();
        ctx->SetRef("###hex.builtin.view.find.name");

        const auto tab = fmt::format("**/{}", "hex.builtin.view.find.sequences"_lang);
        const auto info = ctx->ItemInfo(tab.c_str());
        if (auto *tabBar = ImGui::TabBarFindByID(info.ParentID))
            ctx->ScrollToTabItem(tabBar, info.ID);
        ctx->ItemClick(tab.c_str(), 0, ImGuiTestOpFlags_NoScroll);
        ctx->Yield();
        ctx->ItemClick(fmt::format("**/{}", "hex.ui.common.range.entire_data"_lang).c_str());
        ctx->ItemClick(fmt::format("**/{}", "hex.ui.common.value"_lang).c_str());
        ctx->KeyCharsReplace("abc");
        ctx->ItemClick(ICON_VS_SEARCH);

        // Wait for the search and its deferred result-table update.
        ctx->Yield();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!ctx->IsError() && TaskManager::getRunningTaskCount() != 0 &&
               std::chrono::steady_clock::now() < deadline)
            ctx->Yield();
        ctx->Yield(3);
        IM_CHECK(TaskManager::getRunningTaskCount() == 0);

        // Both boundary matches must select their rebased addresses.
        ctx->ItemClick("**/$$0/##line");
        auto selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1000 && selection->getSize() == 3);
        ctx->ItemClick("**/$$1/##line");
        selection = ImHexApi::HexEditor::getSelection();
        IM_CHECK(selection.has_value() && selection->getStartAddress() == 0x1004 && selection->getSize() == 3);
        IM_CHECK(!ctx->ItemExists("**/$$2/##line"));

        closeFile(ctx);
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
    };


    namespace {

        // Wait for project and provider tasks before using the menu again.
        bool waitForBaseProjectTasks(ImGuiTestContext *ctx) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            do {
                ctx->Yield();
                if (TaskManager::getRunningTaskCount() == 0)
                    return !ctx->IsError();
            } while (!ctx->IsError() && std::chrono::steady_clock::now() < deadline);
            return false;
        }

        // Close the project through the File menu.
        bool closeBaseProjectFromMenu(ImGuiTestContext *ctx) {
            if (!waitForBaseProjectTasks(ctx))
                return false;

            ctx->MenuClick(fmt::format("//##MainMenuBar/{}/{}/{}",
                "hex.builtin.menu.file"_lang, "hex.builtin.menu.file.project"_lang,
                "hex.builtin.menu.file.project.close"_lang).c_str());
            return waitForBaseProjectTasks(ctx) && ProjectManager::isTemporaryProject() &&
                ImHexApi::Provider::getProviders().empty();
        }

    }

    IMGUI_TEST_SEQUENCE("Hex Editor", "Restore base address when reopening a project", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const TestFiles files;
        const std::vector<u8> bytes = { 0x11, 0x22, 0x33 };
        const auto path = files.create("base-project.bin", bytes);
        auto *provider = openFileByInjectedDrop(ctx, path);
        IM_CHECK(provider != nullptr);
        const ProjectCleanup project { files.directory() / "project" };

        // Set the base through the editor before saving the project.
        clickMenu(ctx, "hex.builtin.menu.edit"_lang, "hex.builtin.view.hex_editor.menu.edit.set_base"_lang);
        ctx->SetRef("##hex.builtin.view.hex_editor.menu.edit.set_base");
        ctx->ItemClick("##base_address_input");
        ctx->KeyCharsReplace("1000");
        ctx->ItemClick("hex.ui.common.set"_lang.get());
        IM_CHECK(provider->getBaseAddress() == 0x1000);

        IM_CHECK(ProjectManager::store(project.path));
        IM_CHECK(closeBaseProjectFromMenu(ctx));
        IM_CHECK(ProjectManager::load(project.path));

        // Verify the newly loaded provider and its data at the restored base.
        IM_CHECK(ImHexApi::Provider::getProviders().size() == 1);
        auto *restored = ImHexApi::Provider::get();
        const auto *file = dynamic_cast<prv::IProviderFilePicker *>(restored);
        IM_CHECK(file != nullptr && file->getPickedPath() == path);
        IM_CHECK(restored->getBaseAddress() == 0x1000);
        IM_CHECK(hasBytes(*restored, bytes));
        IM_CHECK(closeBaseProjectFromMenu(ctx));
    };

}
