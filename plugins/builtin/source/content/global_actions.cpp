#include <content/global_actions.hpp>
#include <content/project.hpp>
#include <content/popups/popup_unsaved_changes.hpp>

#include <hex/api/events/events_lifecycle.hpp>
#include <hex/api/events/requests_gui.hpp>
#include <hex/api/imhex_api/provider.hpp>
#include <hex/api/project_manager.hpp>
#include <hex/helpers/fs.hpp>
#include <hex/helpers/logger.hpp>
#include <hex/providers/provider.hpp>

#include <popups/popup_question.hpp>
#include <toasts/toast_notification.hpp>
#include <wolv/utils/string.hpp>
#include <algorithm>

namespace hex::plugin::builtin {

    bool saveProviderData() {
        bool result = true;
        for (auto *provider : ImHexApi::Provider::getProviders()) {
            if (!provider->isDataDirty())
                continue;
            if (provider->isSavable())
                provider->save();
            else if (auto *filePicker = dynamic_cast<prv::IProviderFilePicker *>(provider); filePicker != nullptr && filePicker->flushFile())
                provider->markDataDirty(false);
            result = !provider->isDataDirty() && result;
        }
        return result;
    }

    // Analysis and session state are autosaved. Only binary edits are discarded.
    // All interactive project switches, including recents and the welcome screen,
    // must go through this consistency point before destroying any providers.
    void confirmProjectTransition(std::function<void()> continuation) {
        // The window owns the displayed popup; getOpenPopups() contains only
        // queued popups and cannot detect an already displayed confirmation.
        if (PopupUnsavedChanges::isOpen())
            return;
        if (ProjectManager::hasPath() && !saveProject())
            return;

        std::vector<prv::Provider *> dirtyStates;
        for (auto *provider : ImHexApi::Provider::getProviders()) {
            if (provider->isDataDirty())
                dirtyStates.push_back(provider);
        }
        if (dirtyStates.empty()) {
            continuation();
            return;
        }
        const auto save = [continuation] {
            if (!saveProviderData()) {
                ui::ToastError::open("hex.builtin.popup.error.project.save_data"_lang);
                return false;
            }
            continuation();
            return true;
        };
        PopupUnsavedChanges::open(std::move(dirtyStates), save, std::move(continuation), [] {});
    }

    void openProject(const std::filesystem::path &path) {
        std::error_code pathError;
        if (!std::filesystem::is_regular_file(path / ProjectManager::ProjectDirectory / "project.json", pathError)) {
            ui::ToastError::open("hex.builtin.popup.error.project.not_project"_lang);
            return;
        }
        if (ProjectManager::hasPath()) {
            std::error_code error;
            if (std::filesystem::equivalent(path, ProjectManager::getPath(), error) && !error)
                return;
        }
        confirmProjectTransition([path] {
            if (!ProjectManager::load(path))
                ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.load"_lang, wolv::util::toUTF8String(path)));
        });
    }

    void openProject() {
        fs::openFileBrowser(fs::DialogMode::Folder, {}, [](const auto &path) { openProject(path); });
    }

    void openFolder() {
        fs::openFileBrowser(fs::DialogMode::Folder, {}, [](const auto &path) {
            if (std::filesystem::is_regular_file(path / ProjectManager::ProjectDirectory / "project.json")) {
                openProject(path);
                return;
            }
            ui::PopupQuestion::open("hex.builtin.popup.project.initialize_folder"_unlocalized, [path] {
                confirmProjectTransition([path] {
                    if (const auto error = project::createEmptyProject(path); !error.empty())
                        ui::ToastError::open(error);
                });
            }, [] {});
        });
    }

    void createProject() {
        fs::openFileBrowser(fs::DialogMode::Folder, {}, [](const auto &path) {
            confirmProjectTransition([path] {
                if (const auto error = project::createEmptyProject(path); !error.empty())
                    ui::ToastError::open(error);
            });
        });
    }

    void closeProject() {
        if (!ProjectManager::isFolderProject() || ProjectManager::isTemporaryProject())
            return;
        confirmProjectTransition([] {
            const auto providers = ImHexApi::Provider::getProviders();
            ProjectManager::clearPath();
            EventProjectClosed::post();
            for (auto *provider : providers)
                ImHexApi::Provider::remove(provider, true);
            if (!ProjectManager::loadTemporaryProject())
                ui::ToastError::open("hex.builtin.popup.error.project.restore_session"_lang);
            RequestUpdateWindowTitle::post();
        });
    }

    bool saveProject() {
        if (!ProjectManager::hasPath())
            return saveProjectAs();
        if (!ProjectManager::store()) {
            ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.save_path"_lang,
                wolv::util::toUTF8String(ProjectManager::getPath())));
            return false;
        }
        return true;
    }

    bool saveProjectAs() {
        bool saved = false;
        if (!fs::openFileBrowser(fs::DialogMode::Folder, {}, [&saved](const std::fs::path &path) {
            saved = ProjectManager::store(path);
            if (!saved)
                ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.save_path"_lang, wolv::util::toUTF8String(path)));
        }))
            return false;
        return saved;
    }

}
