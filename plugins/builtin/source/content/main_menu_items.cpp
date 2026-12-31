#include <hex/api/imhex_api/provider.hpp>
#include <hex/api/content_registry/user_interface.hpp>
#include <hex/api/content_registry/data_formatter.hpp>
#include <hex/api/content_registry/reports.hpp>
#include <hex/api/content_registry/views.hpp>
#include <hex/api/content_registry/provider.hpp>
#include <hex/api/content_registry/settings.hpp>

#include <imgui.h>
#include <implot.h>

#include <hex/ui/view.hpp>
#include <hex/api/shortcut_manager.hpp>
#include <hex/api/project_manager.hpp>
#include <hex/api/layout_manager.hpp>
#include <hex/api/achievement_manager.hpp>
#include <hex/api/events/requests_gui.hpp>
#include <hex/api/workspace_manager.hpp>
#include <hex/api/events/events_interaction.hpp>

#include <hex/helpers/crypto.hpp>
#include <hex/helpers/patches.hpp>
#include <hex/providers/provider.hpp>

#include <content/global_actions.hpp>
#include <content/project.hpp>
#include <toasts/toast_notification.hpp>
#include <popups/popup_text_input.hpp>


#include <wolv/io/file.hpp>
#include <wolv/literals.hpp>

#include <romfs/romfs.hpp>
#include <hex/helpers/menu_items.hpp>

#include <GLFW/glfw3.h>
#include <popups/popup_question.hpp>

using namespace std::literals::string_literals;
using namespace wolv::literals;

namespace hex::plugin::builtin {

    namespace {

        bool noRunningTasks() {
            return TaskManager::getRunningTaskCount() == 0;
        }

        bool noRunningTaskAndValidProvider() {
            return noRunningTasks() && ImHexApi::Provider::isValid();
        }

        bool noRunningTaskAndWritableProvider() {
            return noRunningTasks() && ImHexApi::Provider::isValid() && ImHexApi::Provider::get()->isWritable();
        }

    }

    namespace {

        void handleIPSError(IPSError error) {
            TaskManager::doLater([error]{
                switch (error) {
                    case IPSError::InvalidPatchHeader:
                        ui::ToastError::open("hex.builtin.menu.file.export.ips.popup.invalid_patch_header_error"_lang);
                        break;
                    case IPSError::AddressOutOfRange:
                        ui::ToastError::open("hex.builtin.menu.file.export.ips.popup.address_out_of_range_error"_lang);
                        break;
                    case IPSError::PatchTooLarge:
                        ui::ToastError::open("hex.builtin.menu.file.export.ips.popup.patch_too_large_error"_lang);
                        break;
                    case IPSError::InvalidPatchFormat:
                        ui::ToastError::open("hex.builtin.menu.file.export.ips.popup.invalid_patch_format_error"_lang);
                        break;
                    case IPSError::MissingEOF:
                        ui::ToastError::open("hex.builtin.menu.file.export.ips.popup.missing_eof_error"_lang);
                        break;
                }
            });
        }

    }

    // Import
    namespace {

        void importIPSPatch() {
            fs::openFileBrowser(fs::DialogMode::Open, {}, [](const auto &path) {
                TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [path](auto &task) {
                    auto patchData = wolv::io::File(path, wolv::io::File::Mode::Read).readVector();
                    auto patch = Patches::fromIPSPatch(patchData);
                    if (!patch.has_value()) {
                        handleIPSError(patch.error());
                        return;
                    }

                    task.setMaxValue(patch->get().size());

                    auto provider = ImHexApi::Provider::get();

                    for (auto &[address, value] : patch->get()) {
                        provider->write(address, &value, sizeof(value));
                        task.increment();
                    }

                    provider->getUndoStack().groupOperations(patch->get().size(), "hex.builtin.undo_operation.patches"_unlocalized);
                });
            });
        }

        void importIPS32Patch() {
            fs::openFileBrowser(fs::DialogMode::Open, {}, [](const auto &path) {
                TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [path](auto &task) {
                    auto patchData = wolv::io::File(path, wolv::io::File::Mode::Read).readVector();
                    auto patch = Patches::fromIPS32Patch(patchData);
                    if (!patch.has_value()) {
                        handleIPSError(patch.error());
                        return;
                    }

                    task.setMaxValue(patch->get().size());

                    auto provider = ImHexApi::Provider::get();

                    for (auto &[address, value] : patch->get()) {
                        provider->write(address, &value, sizeof(value));
                        task.increment();
                    }

                    provider->getUndoStack().groupOperations(patch->get().size(), "hex.builtin.undo_operation.patches"_unlocalized);
                });
            });
        }

        void importModifiedFile() {
            fs::openFileBrowser(fs::DialogMode::Open, {}, [](const auto &path) {
                TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [path](auto &task) {
                    auto provider = ImHexApi::Provider::get();
                    auto patchData = wolv::io::File(path, wolv::io::File::Mode::Read).readVector();

                    if (patchData.size() != provider->getActualSize()) {
                        ui::ToastError::open("hex.builtin.menu.file.import.modified_file.popup.invalid_size"_lang);
                        return;
                    }

                    const auto baseAddress = provider->getBaseAddress();

                    std::map<u64, u8> patches;
                    for (u64 i = 0; i < patchData.size(); i++) {
                        u8 value = 0;
                        provider->read(baseAddress + i, &value, 1);

                        if (value != patchData[i])
                            patches[baseAddress + i] = patchData[i];
                    }

                    task.setMaxValue(patches.size());

                    for (auto &[address, value] : patches) {
                        provider->write(address, &value, sizeof(value));
                        task.increment();
                    }

                    provider->getUndoStack().groupOperations(patches.size(), "hex.builtin.undo_operation.patches"_unlocalized);
                });
            });
        }

    }

    // Export
    namespace {

        void exportBase64() {
            fs::openFileBrowser(fs::DialogMode::Save, {}, [](const auto &path) {
                TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [path](auto &) {
                    wolv::io::File outputFile(path, wolv::io::File::Mode::Create);
                    if (!outputFile.isValid()) {
                        TaskManager::doLater([] {
                            ui::ToastError::open("hex.builtin.menu.file.export.error.create_file"_lang);
                        });
                        return;
                    }

                    auto provider = ImHexApi::Provider::get();
                    std::vector<u8> bytes(5_MiB);
                    for (u64 address = 0; address < provider->getActualSize(); address += bytes.size()) {
                        bytes.resize(std::min<u64>(bytes.size(), provider->getActualSize() - address));
                        provider->read(provider->getBaseAddress() + address, bytes.data(), bytes.size());

                        outputFile.writeVector(crypt::encode64(bytes));
                    }
                });
            });
        }

        void exportSelectionToFile() {
            fs::openFileBrowser(fs::DialogMode::Save, {}, [](const auto &path) {
                TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [path](auto &task) {
                    wolv::io::File outputFile(path, wolv::io::File::Mode::Create);
                    if (!outputFile.isValid()) {
                        TaskManager::doLater([] {
                            ui::ToastError::open("hex.builtin.menu.file.export.error.create_file"_lang);
                        });
                        return;
                    }

                    auto provider = ImHexApi::Provider::get();
                    std::vector<u8> bytes(5_MiB);

                    auto selection = ImHexApi::HexEditor::getSelection();
                    for (u64 address = selection->getStartAddress(); address <= selection->getEndAddress(); address += bytes.size()) {
                        bytes.resize(std::min<u64>(bytes.size(), selection->getEndAddress() - address + 1));
                        provider->read(address, bytes.data(), bytes.size());

                        outputFile.writeVector(bytes);
                        task.update();
                    }
                });
            });
        }

        void drawExportLanguageMenu() {
            for (const auto &formatter : ContentRegistry::DataFormatter::impl::getExportMenuEntries()) {
                if (menu::menuItem(Lang(formatter.unlocalizedName), Shortcut::None, false, ImHexApi::Provider::isValid() && ImHexApi::Provider::get()->getActualSize() > 0)) {
                    fs::openFileBrowser(fs::DialogMode::Save, {}, [&formatter](const auto &path) {
                        TaskManager::createTask("hex.builtin.task.exporting_data"_unlocalized, ProgressValue::None(), [&formatter, path](auto&){
                            auto provider = ImHexApi::Provider::get();
                            auto selection = ImHexApi::HexEditor::getSelection()
                                    .value_or(
                                            ImHexApi::HexEditor::ProviderRegion {
                                                { .address=provider->getBaseAddress(), .size=provider->getSize() },
                                                provider
                                            });

                            auto result = formatter.callback(provider, selection.getStartAddress(), selection.getSize(), false);

                            wolv::io::File file(path, wolv::io::File::Mode::Create);
                            if (!file.isValid()) {
                                TaskManager::doLater([] {
                                    ui::ToastError::open("hex.builtin.menu.file.export.as_language.popup.export_error"_lang);
                                });
                                return;
                            }

                            file.writeString(result);
                        });
                    });
                }
            }
        }

        void exportReport() {
            TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [](auto &) {
                std::string data;

                for (const auto &provider : ImHexApi::Provider::getProviders()) {
                    data += fmt::format("# {}", provider->getName());
                    data += "\n\n";

                    for (const auto &generator : ContentRegistry::Reports::impl::getGenerators()) {
                        data += generator.callback(provider);
                        data += "\n\n";
                    }
                    data += "\n\n";
                }

                TaskManager::doLater([data] {
                    fs::openFileBrowser(fs::DialogMode::Save, { { "Markdown File", "md" }}, [&data](const auto &path) {
                        auto file = wolv::io::File(path, wolv::io::File::Mode::Create);
                        if (!file.isValid()) {
                            ui::ToastError::open("hex.builtin.menu.file.export.report.popup.export_error"_lang);
                            return;
                        }

                        file.writeString(data);
                    });
                });
            });
        }

        void exportIPSPatch() {
            auto provider = ImHexApi::Provider::get();

            auto patches = Patches::fromProvider(provider);
            if (!patches.has_value()) {
                handleIPSError(patches.error());
                return;
            }

            // Make sure there's no patch at address 0x00454F46 because that would cause the patch to contain the sequence "EOF" which signals the end of the patch
            if (!patches->get().contains(0x00454F45) && patches->get().contains(0x00454F46)) {
                u8 value = 0;
                provider->read(0x00454F45, &value, sizeof(u8));
                patches->get().at(0x00454F45) = value;
            }

            TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [patches](auto &) {
                auto data = patches->toIPSPatch();

                TaskManager::doLater([data] {
                    fs::openFileBrowser(fs::DialogMode::Save, {}, [&data](const auto &path) {
                        auto file = wolv::io::File(path, wolv::io::File::Mode::Create);
                        if (!file.isValid()) {
                            ui::ToastError::open("hex.builtin.menu.file.export.ips.popup.export_error"_lang);
                            return;
                        }

                        if (data.has_value()) {
                            const auto& bytes = data.value();
                            file.writeVector(bytes);
                            EventPatchCreated::post(bytes.data(), bytes.size(), PatchKind::IPS);
                        } else {
                            handleIPSError(data.error());
                        }
                    });
                });
            });
        }

        void exportIPS32Patch() {
            auto provider = ImHexApi::Provider::get();

            auto patches = Patches::fromProvider(provider);
            if (!patches.has_value()) {
                handleIPSError(patches.error());
                return;
            }

            // Make sure there's no patch at address 0x45454F46 because that would cause the patch to contain the sequence "*EOF" which signals the end of the patch
            if (!patches->get().contains(0x45454F45) && patches->get().contains(0x45454F46)) {
                u8 value = 0;
                provider->read(0x45454F45, &value, sizeof(u8));
                patches->get().at(0x45454F45) = value;
            }

            TaskManager::createTask("hex.ui.common.processing"_unlocalized, ProgressValue::None(), [patches](auto &) {
                auto data = patches->toIPS32Patch();

                TaskManager::doLater([data] {
                    fs::openFileBrowser(fs::DialogMode::Save, {}, [&data](const auto &path) {
                        auto file = wolv::io::File(path, wolv::io::File::Mode::Create);
                        if (!file.isValid()) {
                            ui::ToastError::open("hex.builtin.menu.file.export.ips.popup.export_error"_lang);
                            return;
                        }

                        if (data.has_value()) {
                            const std::vector<u8>& bytes = data.value();
                            file.writeVector(bytes);
                            EventPatchCreated::post(bytes.data(), bytes.size(), PatchKind::IPS32);
                        } else {
                            handleIPSError(data.error());
                        }
                    });
                });
            });
        }

    }


    /**
     * @brief returns true if there is a currently selected provider, and it is possibl to dump data from it
     */
    bool isProviderDumpable() {
        auto provider = ImHexApi::Provider::get();
        return ImHexApi::Provider::isValid() && provider->isDumpable();
    }

    static void createFileMenu() {

        ContentRegistry::UserInterface::registerMainMenuItem("hex.builtin.menu.file"_unlocalized, 1000);

        /* Create File */
        const auto createFile = [] {
            std::ignore = project::createProjectFile();
        };

        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.create_file"_unlocalized }, ICON_VS_FILE, 1050, CTRLCMD + Keys::N + AllowWhileTyping + ShowOnWelcomeScreen,
            createFile,
            noRunningTasks
        );

        ContentRegistry::UserInterface::addTaskBarMenuItem({ "hex.builtin.menu.file.create_file"_unlocalized }, 100,
            createFile,
            noRunningTasks
        );

        /* Open File */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.open_file"_unlocalized }, ICON_VS_FOLDER_OPENED, 1100, CTRLCMD + Keys::O + AllowWhileTyping + ShowOnWelcomeScreen, [] {
            RequestOpenWindow::post("Open File");
        }, noRunningTasks);

        ContentRegistry::UserInterface::addTaskBarMenuItem({ "hex.builtin.menu.file.open_file"_unlocalized }, 200, [] {
            RequestOpenWindow::post("Open File");
        }, noRunningTasks);

        /* Open Other */
        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.open_other"_unlocalized}, ICON_VS_TELESCOPE, 1150, [] {
            for (const auto &[unlocalizedProviderName, icon, _, hidden] : ContentRegistry::Provider::impl::getEntries()) {
                if (hidden)
                    continue;

                if (menu::menuItemEx(Lang(unlocalizedProviderName), icon))
                    ImHexApi::Provider::createProvider(unlocalizedProviderName);
            }
        }, noRunningTasks, nullptr, true);

        /* Reload Provider */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.reload_provider"_unlocalized}, ICON_VS_REFRESH, 1250, CTRLCMD + Keys::R + AllowWhileTyping + ShowOnWelcomeScreen, [] {
            auto provider = ImHexApi::Provider::get();

            provider->close();
            if (provider->open().isFailure())
                ImHexApi::Provider::remove(provider, true);

            EventDataChanged::post(provider);
        }, noRunningTaskAndValidProvider, ContentRegistry::Views::getViewByName("hex.builtin.view.hex_editor.name"_unlocalized));


        /* Project open / save */
        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.project"_unlocalized }, ICON_VS_NOTEBOOK, 1400, []{}, noRunningTasks);

        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.project"_unlocalized, "hex.builtin.menu.file.project.open"_unlocalized }, ICON_VS_ROOT_FOLDER_OPENED, 1410,
                                                CTRL + ALT + Keys::O + AllowWhileTyping,
                                                 [] { openProject(); }, noRunningTasks);

        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.project"_unlocalized, "hex.builtin.menu.file.project.create"_unlocalized }, ICON_VS_NEW_FOLDER, 1500,
                                                  CTRLCMD + ALT + Keys::N + AllowWhileTyping,
                                                  createProject, noRunningTasks);

        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.project"_unlocalized, "hex.builtin.menu.file.project.save_session"_unlocalized }, ICON_VS_SAVE_AS, 1501,
                                                  ALT + SHIFT + Keys::S + AllowWhileTyping,
                                                  saveProjectAs, [] { return noRunningTasks() && ProjectManager::isTemporaryProject(); });
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.project"_unlocalized, "hex.builtin.menu.file.project.open_folder"_unlocalized }, ICON_VS_FOLDER_OPENED, 1502,
                                                  Shortcut::None, openFolder, noRunningTasks);
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.project"_unlocalized, "hex.builtin.menu.file.project.export"_unlocalized }, ICON_VS_SAVE_AS, 1503,
                                                  Shortcut::None, [] {
            if (ImHexApi::Provider::isDataDirty()) {
                ui::ToastError::open("hex.builtin.popup.error.project.export.unsaved"_lang);
                return;
            }
            ui::PopupQuestion::open("hex.builtin.popup.project.export.description"_unlocalized, [] {
                fs::openFileBrowser(fs::DialogMode::Folder, {}, [](const auto &path) {
                    if (const auto error = project::exportProject(path, true); !error.empty())
                        ui::ToastError::open(error);
                });
            }, [] {});
        }, [] { return noRunningTasks() && ProjectManager::isFolderProject(); });

        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.project"_unlocalized, "hex.builtin.menu.file.project.close"_unlocalized }, ICON_VS_CLOSE, 1510,
                                                  Shortcut::None,
                                                  closeProject, [&] { return noRunningTasks() && ProjectManager::isFolderProject() && !ProjectManager::isTemporaryProject(); });


        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.file"_unlocalized }, 2000);

        /* Import */
        {
            ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.import"_unlocalized }, ICON_VS_SIGN_IN, 5140, []{}, [] {
                return noRunningTasks() && (ImHexApi::Provider::isValid() || ProjectManager::isFolderProject());
            });

            /* IPS */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.import"_unlocalized, "hex.builtin.menu.file.import.ips"_unlocalized }, ICON_VS_GIT_PULL_REQUEST_NEW_CHANGES, 5150,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    importIPSPatch,
                                                    noRunningTaskAndWritableProvider);

            /* IPS32 */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.import"_unlocalized, "hex.builtin.menu.file.import.ips32"_unlocalized }, ICON_VS_GIT_PULL_REQUEST_NEW_CHANGES, 5200,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    importIPS32Patch,
                                                    noRunningTaskAndWritableProvider);

            /* Modified File */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.import"_unlocalized, "hex.builtin.menu.file.import.modified_file"_unlocalized }, ICON_VS_FILES, 5300,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    importModifiedFile,
                                                    noRunningTaskAndWritableProvider);
        }

        /* Export */
        /* Only make them accessible if the current provider is dumpable */
        {
            ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized }, ICON_VS_SIGN_OUT, 6000, []{}, isProviderDumpable);

            /* Selection to File */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized, "hex.builtin.menu.file.export.selection_to_file"_unlocalized }, ICON_VS_FILE_BINARY, 6010,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    exportSelectionToFile,
                                                    ImHexApi::HexEditor::isSelectionValid);

            /* Base 64 */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized, "hex.builtin.menu.file.export.base64"_unlocalized }, ICON_VS_NOTE, 6020,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    exportBase64,
                                                    isProviderDumpable);

            /* Language */
            ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized, "hex.builtin.menu.file.export.as_language"_unlocalized }, ICON_VS_CODE, 6030,
                                                    drawExportLanguageMenu,
                                                    isProviderDumpable);

            /* Report */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized, "hex.builtin.menu.file.export.report"_unlocalized }, ICON_VS_MARKDOWN, 6040,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    exportReport,
                                                    ImHexApi::Provider::isValid);

            ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized }, 6050);

            /* IPS */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized, "hex.builtin.menu.file.export.ips"_unlocalized }, ICON_VS_GIT_PULL_REQUEST_NEW_CHANGES, 6100,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    exportIPSPatch,
                                                    isProviderDumpable);

            /* IPS32 */
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.export"_unlocalized, "hex.builtin.menu.file.export.ips32"_unlocalized }, ICON_VS_GIT_PULL_REQUEST_NEW_CHANGES, 6150,
                                                    ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping,
                                                    exportIPS32Patch,
                                                    isProviderDumpable);
        }

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.file"_unlocalized }, 10000);

        /* Close Provider */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.close"_unlocalized}, ICON_VS_CHROME_CLOSE, 10050, CTRLCMD + Keys::W + AllowWhileTyping, [] {
            ImHexApi::Provider::remove(ImHexApi::Provider::get());
        }, noRunningTaskAndValidProvider);

        /* Quit ImHex */
        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.file"_unlocalized, "hex.builtin.menu.file.quit"_unlocalized}, ICON_VS_CLOSE_ALL, 10100, ALT + Keys::F4 + AllowWhileTyping, [] {
            ImHexApi::System::closeImHex();
        });
    }

    static void createEditMenu() {
        ContentRegistry::UserInterface::registerMainMenuItem("hex.builtin.menu.edit"_unlocalized, 2000);
    }

    static void createViewMenu() {
        ContentRegistry::UserInterface::registerMainMenuItem("hex.builtin.menu.view"_unlocalized, 3000);

        #if !defined(OS_WEB)
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.view"_unlocalized, "hex.builtin.menu.view.always_on_top"_unlocalized }, ICON_VS_PINNED, 1000, Keys::F10 + AllowWhileTyping, [] {
                static bool state = false;

                state = !state;
                glfwSetWindowAttrib(ImHexApi::System::getMainWindowHandle(), GLFW_FLOATING, state);
            }, []{ return true; }, []{ return glfwGetWindowAttrib(ImHexApi::System::getMainWindowHandle(), GLFW_FLOATING); });
        #endif

        #if !defined(OS_MACOS) && !defined(OS_WEB)
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.view"_unlocalized, "hex.builtin.menu.view.fullscreen"_unlocalized }, ICON_VS_SCREEN_FULL, 2000, Keys::F11 + AllowWhileTyping, [] {
                static bool state = false;
                static ImVec2 position, size;

                state = !state;


                const auto window = ImHexApi::System::getMainWindowHandle();
                if (state) {
                    position = ImHexApi::System::getMainWindowPosition();
                    size     = ImHexApi::System::getMainWindowSize();

                    const auto monitor = glfwGetPrimaryMonitor();
                    const auto videoMode = glfwGetVideoMode(monitor);

                    glfwSetWindowMonitor(window, monitor, 0, 0, videoMode->width, videoMode->height, videoMode->refreshRate);
                } else {
                    glfwSetWindowMonitor(window, nullptr, position.x, position.y, size.x, size.y, 0);
                    glfwSetWindowAttrib(window, GLFW_DECORATED, ImHexApi::System::isBorderlessWindowModeEnabled() ? GLFW_FALSE : GLFW_TRUE);
                }

            }, []{ return true; }, []{ return glfwGetWindowMonitor(ImHexApi::System::getMainWindowHandle()) != nullptr; });
        #endif

        #if !defined(OS_WEB)
            ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.view"_unlocalized }, 3000);
        #endif

        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.view"_unlocalized }, 4000, [] {
            auto getSortedViews = [] {
                std::vector<std::pair<std::string, View*>> views;
                for (auto &[name, view] : ContentRegistry::Views::impl::getEntries()) {
                    if (view->hasViewMenuItemEntry())
                        views.emplace_back(name, view.get());
                }

                std::ranges::sort(views, [](const auto &a, const auto &b) {
                    return std::string_view(Lang(a.first)) < std::string_view(Lang(b.first));
                });

                return views;
            };

            for (auto &[name, view] : getSortedViews()) {
                auto &state = view->getWindowOpenState();

                if (menu::menuItemEx(Lang(name), view->getIcon(), Shortcut::None, state, ImHexApi::Provider::isValid() && !LayoutManager::isLayoutLocked()))
                    state = !state;
            }
        });

    }

    static void createLayoutMenu() {
        LayoutManager::reload();

        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.workspace"_unlocalized, "hex.builtin.menu.workspace.layout"_unlocalized }, ICON_VS_LAYOUT, 1050, []{}, ImHexApi::Provider::isValid);

        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.workspace"_unlocalized, "hex.builtin.menu.workspace.layout"_unlocalized, "hex.builtin.menu.workspace.layout.save"_unlocalized }, 1100, ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping, [] {
            ui::PopupTextInput::open("hex.builtin.popup.save_layout.title"_unlocalized, "hex.builtin.popup.save_layout.desc"_unlocalized, [](const std::string &name) {
                LayoutManager::save(name);
            });
        }, ImHexApi::Provider::isValid);

        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.workspace"_unlocalized, "hex.builtin.menu.workspace.layout"_unlocalized }, ICON_VS_LAYOUT, 1150, [] {
            bool locked = LayoutManager::isLayoutLocked();
            if (menu::menuItemEx("hex.builtin.menu.workspace.layout.lock"_lang, ICON_VS_LOCK, ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping, locked, ImHexApi::Provider::isValid())) {
                LayoutManager::lockLayout(!locked);
                ContentRegistry::Settings::write<bool>("hex.builtin.setting.interface"_unlocalized, "hex.builtin.setting.interface.layout_locked"_untranslated, !locked);
            }
        });

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.workspace"_unlocalized, "hex.builtin.menu.workspace.layout"_unlocalized }, 1200);

        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.workspace"_unlocalized, "hex.builtin.menu.workspace.layout"_unlocalized }, 2000, [] {
            for (const auto &path : romfs::list("layouts")) {
                if (menu::menuItem(wolv::util::capitalizeString(path.stem().string()).c_str(), ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping, false, ImHexApi::Provider::isValid())) {
                    LayoutManager::loadFromString(std::string(romfs::get(path).string()));
                }
            }

            bool shiftPressed = ImGui::GetIO().KeyShift;
            for (auto &[name, path] : LayoutManager::getLayouts()) {
                if (menu::menuItem(fmt::format("{}{}", name, shiftPressed ? " " ICON_VS_CHROME_CLOSE : "").c_str(), ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping, false, ImHexApi::Provider::isValid())) {
                    if (shiftPressed) {
                        LayoutManager::removeLayout(name);
                        break;
                    } else {
                        LayoutManager::load(path);
                    }
                }
            }
        });
    }

    static void createWorkspaceMenu() {
        ContentRegistry::UserInterface::registerMainMenuItem("hex.builtin.menu.workspace"_unlocalized, 4000);

        createLayoutMenu();

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.workspace"_unlocalized }, 3000);

        ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.workspace"_unlocalized, "hex.builtin.menu.workspace.create"_unlocalized }, ICON_VS_ADD, 3100, ShortcutManager::generateUnassignedShortcut() + AllowWhileTyping, [] {
            ui::PopupTextInput::open("hex.builtin.popup.create_workspace.title"_unlocalized, "hex.builtin.popup.create_workspace.desc"_unlocalized, [](const std::string &name) {
                WorkspaceManager::createWorkspace(name);
            });
        }, ImHexApi::Provider::isValid);

        ContentRegistry::UserInterface::addMenuItemSubMenu({ "hex.builtin.menu.workspace"_unlocalized }, 3200, [] {
            const auto &workspaces = WorkspaceManager::getWorkspaces();

            bool shiftPressed = ImGui::GetIO().KeyShift;
            for (auto it = workspaces.begin(); it != workspaces.end(); ++it) {
                const auto &[name, workspace] = *it;

                bool canRemove = shiftPressed && !workspace.builtin;
                if (menu::menuItem(fmt::format("{}{}", name, canRemove ? " " ICON_VS_CHROME_CLOSE : "").c_str(), Shortcut::None, it == WorkspaceManager::getCurrentWorkspace(), ImHexApi::Provider::isValid())) {
                    if (canRemove) {
                        WorkspaceManager::removeWorkspace(name);
                        break;
                    } else {
                        WorkspaceManager::switchWorkspace(name);
                    }
                }
            }
        });
    }

    static void createExtrasMenu() {
        ContentRegistry::UserInterface::registerMainMenuItem("hex.builtin.menu.extras"_unlocalized, 5000);

        ContentRegistry::UserInterface::addMenuItemSeparator({ "hex.builtin.menu.extras"_unlocalized }, 2600);

        #if defined(IMHEX_ENABLE_UPDATER)
            ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.extras"_unlocalized, "hex.builtin.menu.extras.check_for_update"_unlocalized }, ICON_VS_SYNC, 2700, Shortcut::None, [] {
                TaskManager::createBackgroundTask("Checking for updates", [] {
                    auto versionString = ImHexApi::System::checkForUpdate();
                    if (!versionString.has_value()) {
                        ui::ToastInfo::open("hex.builtin.popup.no_update_available"_lang);
                        return;
                    }

                    ui::PopupQuestion::open(UntranslatedString(fmt::format(fmt::runtime("hex.builtin.popup.update_available"_lang.get()), versionString.value())), [] {
                        ImHexApi::System::updateImHex(ImHexApi::System::isNightlyBuild() ? ImHexApi::System::UpdateType::Nightly : ImHexApi::System::UpdateType::Stable);
                    }, [] { });
                });
            });

            if (ImHexApi::System::isNightlyBuild()) {
                ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.extras"_unlocalized, "hex.builtin.menu.extras.switch_to_stable"_unlocalized }, ICON_VS_ROCKET, 2750, Shortcut::None, [] {
                    ImHexApi::System::updateImHex(ImHexApi::System::UpdateType::Stable);
                });
            } else {
                ContentRegistry::UserInterface::addMenuItem({ "hex.builtin.menu.extras"_unlocalized, "hex.builtin.menu.extras.switch_to_nightly"_unlocalized }, ICON_VS_ROCKET, 2750, Shortcut::None, [] {
                    ImHexApi::System::updateImHex(ImHexApi::System::UpdateType::Nightly);
                });
            }
        #endif
    }

    static void createHelpMenu() {
        ContentRegistry::UserInterface::registerMainMenuItem("hex.builtin.menu.help"_unlocalized, 6000);
    }


    void registerMainMenuEntries() {
        createFileMenu();
        createEditMenu();
        createViewMenu();
        createWorkspaceMenu();
        createExtrasMenu();
        createHelpMenu();
    }

}
