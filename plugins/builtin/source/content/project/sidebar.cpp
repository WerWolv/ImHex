#include <content/project/internal.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <unordered_set>

#include <hex/api/content_registry/file_type_handler.hpp>
#include <hex/api/content_registry/provider.hpp>
#include <hex/api/imhex_api/provider.hpp>
#include <hex/api/project_manager.hpp>
#include <hex/api/task_manager.hpp>
#include <hex/api/events/requests_interaction.hpp>
#include <hex/helpers/fmt.hpp>
#include <hex/helpers/fs.hpp>
#include <hex/helpers/logger.hpp>
#include <hex/providers/file_backed_provider_data.hpp>
#include <hex/providers/provider.hpp>
#include <hex/ui/imgui_imhex_extensions.h>

#include <fonts/fonts.hpp>
#include <fonts/tabler_icons.hpp>
#include <fonts/vscode_icons.hpp>
#include <popups/popup_question.hpp>
#include <toasts/toast_notification.hpp>

#include <wolv/utils/string.hpp>

#include <imgui_internal.h>
#include <nlohmann/json.hpp>

namespace hex::plugin::builtin::project::impl {

    namespace {

        enum class InlineEditMode {
            CreateFile,
            CreateFolder,
            Rename
        };

        struct InlineEdit {
            InlineEditMode mode;
            std::fs::path directory;
            std::fs::path source;
            std::string typeId;
            std::string name;
            bool focus = true;
        };

        std::optional<InlineEdit> s_inlineEdit;
        std::set<std::fs::path> s_selectedEntries;
        std::vector<std::fs::path> s_clipboard;
        bool s_cutClipboard = false;
        bool associateFile(prv::Provider *provider, const std::fs::path &relativePath);

        std::fs::path lastTrashedEntry() {
            std::fs::path result;
            std::error_code error;
            const auto directory = ProjectManager::getProjectRoot() / ProjectManager::ProjectDirectory / "trash";
            for (std::fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
                if (it->is_directory(error) && std::fs::exists(it->path() / "entry") &&
                    std::fs::is_regular_file(it->path() / "original.json") && it->path() > result)
                    result = it->path();
            }
            return result;
        }

        FileBackedProviderDataBase *getDataTypeForFile(const std::fs::path &path) {
            auto extension = path.extension().string();
            if (extension.starts_with('.'))
                extension.erase(extension.begin());

            for (auto *data : FileBackedProviderDataRegistry::getTypes()) {
                for (const auto &filter : data->getType().extensions) {
                    if (filter.spec == extension)
                        return data;
                }
            }
            return nullptr;
        }

        bool showAnalysisEditor(FileBackedProviderDataBase *data, prv::Provider *provider) {
            if (data == nullptr || provider == nullptr)
                return false;
            ImHexApi::Provider::setCurrentProvider(provider);
            return data->openEditor(provider);
        }

        void openAnalysisFile(const std::fs::path &path) {
            auto *data = getDataTypeForFile(path);
            if (data != nullptr) {
                auto providers = ImHexApi::Provider::getProviders();
                // Prefer the selected source when a file is shared.
                const auto *current = ImHexApi::Provider::get();
                std::stable_sort(providers.begin(), providers.end(), [current](const auto *left, const auto *right) {
                    return (left == current) > (right == current);
                });
                for (auto *provider : providers) {
                    const auto binding = data->getBinding(provider);
                    if (binding.has_value() && isSameFile(*binding, path) && showAnalysisEditor(data, provider))
                        return;
                }
                for (const auto &[id, associations] : state().associations) {
                    const auto entry = associations.find(data->getType().typeId);
                    if (entry == associations.end())
                        continue;
                    const auto candidate = entry->second.is_absolute() ? entry->second : ProjectManager::getProjectRoot() / entry->second;
                    if (!isSameFile(candidate, path) || getProviderById(id) != nullptr)
                        continue;
                    const auto result = openStoredProjectProvider(id);
                    if (result.isFailure()) {
                        ui::ToastError::open(std::string(result.getErrorMessage()));
                        return;
                    }
                    if (showAnalysisEditor(data, getProviderById(id)))
                        return;
                }
            }
            // An unassociated file is a document, not an instruction to replace
            // the current source's analysis. Applying it is a separate action.
            fs::openFileExternal(path);
        }

        bool isReservedProjectPath(const std::fs::path &path) {
            return std::ranges::any_of(path, [](const auto &part) { return part == ProjectManager::ProjectDirectory; });
        }

        bool isValidEntryName(const std::string &name) {
            const auto path = std::fs::path(name);
            return !name.empty() && path != "." && path != ".." && path == path.filename() && path != ProjectManager::ProjectDirectory;
        }

        bool isSameOrDescendant(const std::fs::path &path, const std::fs::path &base) {
            const auto normalizedPath = path.lexically_normal();
            const auto normalizedBase = base.lexically_normal();
            if (normalizedPath == normalizedBase)
                return true;

            const auto relative = normalizedPath.lexically_relative(normalizedBase);
            return !relative.empty() && !relative.is_absolute() &&
                   std::ranges::none_of(relative, [](const auto &part) { return part == ".."; });
        }

        std::fs::path remapProjectPath(const std::fs::path &path, const std::fs::path &source, const std::fs::path &destination) {
            if (path.lexically_normal() == source.lexically_normal())
                return destination.lexically_normal();
            return (destination / path.lexically_normal().lexically_relative(source.lexically_normal())).lexically_normal();
        }

        bool containsProviderFile(const std::fs::path &relativePath) {
            const auto root = ProjectManager::getProjectRoot();
            std::error_code error;
            const auto canonicalRoot = std::fs::weakly_canonical(root, error);
            if (error)
                return false;

            for (const auto &lockedFilePath : prv::IProviderFileBacked::getAllLockedFiles()) {
                error.clear();
                const auto providerRelativePath = std::fs::weakly_canonical(lockedFilePath, error).lexically_relative(canonicalRoot);
                if (!error && isSameOrDescendant(providerRelativePath, relativePath))
                    return true;
            }

            return false;
        }

        void showProjectFileError(const UnlocalizedString &message, const UnlocalizedString &detailedMessage,
                                  const std::fs::path &path, const std::error_code &error = {}) {
            if (error)
                ui::ToastError::open(fmt::format(Lang(detailedMessage), path.generic_string(), error.message()));
            else
                ui::ToastError::open(fmt::format(Lang(message), path.generic_string()));
        }

        bool moveProjectEntryInternal(const std::fs::path &source, const std::fs::path &destination) {
            if (TaskManager::getRunningTaskCount() > 0)
                return false;
            if (!isSafeProjectPath(source) || !isSafeProjectPath(destination) ||
                isReservedProjectPath(source) || isReservedProjectPath(destination) || source == destination)
                return false;

            const auto root = ProjectManager::getProjectRoot();
            const auto sourcePath = root / source;
            const auto destinationPath = root / destination;
            std::error_code error;
            if (!std::fs::exists(sourcePath, error) || std::fs::exists(destinationPath, error) || error) {
                showProjectFileError("hex.builtin.popup.error.project.entry.move"_unlocalized, "hex.builtin.popup.error.project.entry.move.details"_unlocalized, source, error);
                return false;
            }

            const bool sourceIsDirectory = std::fs::is_directory(sourcePath, error);
            if (sourceIsDirectory && isSameOrDescendant(destination, source)) {
                ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.entry.move_into_self"_lang, source.generic_string()));
                return false;
            }

            struct ProviderFileRelocation {
                prv::Provider *provider;
                prv::IProviderFilePicker *filePicker;
                std::fs::path oldPath;
                std::fs::path newPath;
            };
            std::vector<ProviderFileRelocation> providerRelocations;
            const auto canonicalRoot = std::fs::weakly_canonical(root, error);
            for (auto *provider : ImHexApi::Provider::getProviders()) {
                auto *fileBacked = dynamic_cast<prv::IProviderFileBacked *>(provider);
                if (fileBacked == nullptr)
                    continue;

                for (const auto &backedPath : fileBacked->getBackedFiles()) {
                    error.clear();
                    const auto relativeBackedPath = std::fs::weakly_canonical(backedPath, error).lexically_relative(canonicalRoot);
                    if (error || !isSameOrDescendant(relativeBackedPath, source))
                        continue;

                    auto *filePicker = dynamic_cast<prv::IProviderFilePicker *>(provider);
                    if (filePicker == nullptr || !isSameFile(filePicker->getPickedPath(), backedPath)) {
                        ui::ToastError::open("hex.builtin.popup.error.project.entry.backing_file_in_use"_lang);
                        return false;
                    }
                    if (provider->isDataDirty()) {
                        ui::ToastError::open("hex.builtin.popup.error.project.entry.save_before_move"_lang);
                        return false;
                    }
                    if (std::ranges::none_of(providerRelocations, [provider](const auto &entry) { return entry.provider == provider; })) {
                        const auto oldPath = filePicker->getPickedPath();
                        const auto relativePath = std::fs::weakly_canonical(oldPath, error).lexically_relative(canonicalRoot);
                        providerRelocations.push_back({ provider, filePicker, oldPath,
                            root / remapProjectPath(relativePath, source, destination) });
                    }
                }
            }
            if (containsProviderFile(source) && providerRelocations.empty()) {
                ui::ToastError::open("hex.builtin.popup.error.project.entry.backing_file_in_use"_lang);
                return false;
            }

            struct BindingRelocation {
                prv::Provider *provider;
                std::string typeId;
                std::fs::path path;
            };
            std::vector<BindingRelocation> bindingRelocations;
            auto updatedAssociations = state().associations;
            for (auto &[providerId, entries] : updatedAssociations) {
                auto *provider = getProviderById(providerId);
                for (auto &[typeId, path] : entries) {
                    if (path.is_absolute() || !isSameOrDescendant(path, source))
                        continue;

                    const auto oldPath = path;
                    path = remapProjectPath(path, source, destination);
                    if (provider != nullptr) {
                        const auto binding = FileBackedProviderDataRegistry::getBinding(provider, typeId);
                        if (binding.has_value() && binding->lexically_normal() == (root / oldPath).lexically_normal())
                            bindingRelocations.push_back({ provider, typeId, root / path });
                    }
                }
            }

            auto updatedProviderSettings = state().projectProviderSettings;
            for (auto &[id, serializedSettings] : updatedProviderSettings) {
                if (getProviderById(id) != nullptr)
                    continue;

                try {
                    auto descriptor = nlohmann::json::parse(serializedSettings);
                    const auto providerType = UnlocalizedString(descriptor.at("type").get<std::string>());
                    const auto provider = ContentRegistry::Provider::impl::create(providerType);
                    if (provider == nullptr || dynamic_cast<prv::IProviderFilePicker *>(provider.get()) == nullptr)
                        continue;

                    auto &settings = descriptor.at("settings");
                    if (!settings.contains("path") || !settings["path"].is_string())
                        continue;

                    const auto storedPathString = settings["path"].get<std::string>();
                    const auto storedPath = std::fs::path(std::u8string(storedPathString.begin(), storedPathString.end()));
                    error.clear();
                    const auto absolutePath = std::fs::weakly_canonical(storedPath.is_absolute() ? storedPath : root / storedPath, error);
                    const auto relativePath = absolutePath.lexically_relative(canonicalRoot);
                    if (error || !isSameOrDescendant(relativePath, source))
                        continue;

                    const auto remappedPath = remapProjectPath(relativePath, source, destination);
                    settings["path"] = wolv::io::fs::toNormalizedPathString(storedPath.is_absolute() ? root / remappedPath : remappedPath);
                    serializedSettings = descriptor.dump(4);
                } catch (const std::exception &exception) {
                    log::warn("Failed to update project provider {} while moving '{}': {}", id, source.string(), exception.what());
                }
            }

            if (providerRelocations.empty()) {
                std::fs::rename(sourcePath, destinationPath, error);
                if (error) {
                    showProjectFileError("hex.builtin.popup.error.project.entry.move"_unlocalized, "hex.builtin.popup.error.project.entry.move.details"_unlocalized, source, error);
                    return false;
                }
            } else {
                for (const auto &entry : providerRelocations) {
                    if (entry.provider->isWritable() && !entry.filePicker->flushFile()) {
                        showProjectFileError("hex.builtin.popup.error.project.entry.move"_unlocalized, "hex.builtin.popup.error.project.entry.move.details"_unlocalized, source);
                        return false;
                    }
                }

                for (const auto &entry : providerRelocations) {
                    entry.provider->close();
                    entry.filePicker->setPickedPath({});
                }

                const auto reopenProviders = [&](const bool atDestination) {
                    bool result = true;
                    for (const auto &entry : providerRelocations) {
                        entry.filePicker->setPickedPath(atDestination ? entry.newPath : entry.oldPath);
                        const auto openResult = entry.provider->open();
                        result = !openResult.isFailure() && !openResult.isRedirecting() &&
                            entry.provider->isAvailable() && entry.provider->isReadable() && result;
                    }
                    return result;
                };

                std::fs::rename(sourcePath, destinationPath, error);
                if (error) {
                    if (!reopenProviders(false))
                        log::error("Failed to reopen provider after moving '{}' failed", source.string());
                    showProjectFileError("hex.builtin.popup.error.project.entry.move"_unlocalized, "hex.builtin.popup.error.project.entry.move.details"_unlocalized, source, error);
                    return false;
                }

                if (!reopenProviders(true)) {
                    for (const auto &entry : providerRelocations) {
                        entry.provider->close();
                        entry.filePicker->setPickedPath({});
                    }
                    error.clear();
                    std::fs::rename(destinationPath, sourcePath, error);
                    if (!error && !reopenProviders(false))
                        log::error("Failed to reopen provider after rolling back move of '{}'", source.string());
                    showProjectFileError("hex.builtin.popup.error.project.entry.move"_unlocalized, "hex.builtin.popup.error.project.entry.move.details"_unlocalized, source);
                    return false;
                }
            }

            for (const auto &[provider, typeId, path] : bindingRelocations) {
                if (!FileBackedProviderDataRegistry::relocate(provider, typeId, path))
                    log::error("Failed to relocate provider data binding '{}' to '{}'", typeId, path.string());
            }
            state().associations = std::move(updatedAssociations);
            state().projectProviderSettings = std::move(updatedProviderSettings);
            for (const auto &entry : providerRelocations)
                snapshotProviderSettings(entry.provider);
            if (!ProjectManager::store()) {
                log::error("Failed to persist project after moving '{}' to '{}'", source.string(), destination.string());
                showProjectFileError("hex.builtin.popup.error.project.entry.move"_unlocalized, "hex.builtin.popup.error.project.entry.move.details"_unlocalized, destination);
                return false;
            }
            return true;
        }

        bool deleteProjectEntry(const std::fs::path &relativePath) {
            if (TaskManager::getRunningTaskCount() > 0)
                return false;
            if (!isSafeProjectPath(relativePath) || isReservedProjectPath(relativePath) || containsProviderFile(relativePath)) {
                showProjectFileError("hex.builtin.popup.error.project.entry.delete"_unlocalized, "hex.builtin.popup.error.project.entry.delete.details"_unlocalized, relativePath);
                return false;
            }

            const auto path = ProjectManager::getProjectRoot() / relativePath;
            // Keep recovery data inside the project rather than permanently
            // deleting it. This works consistently on all supported platforms.
            if (!ProjectManager::store())
                return false;
            std::error_code error;
            const auto trash = ProjectManager::getProjectRoot() / ProjectManager::ProjectDirectory / "trash";
            std::fs::create_directories(trash, error);
            if (error)
                return false;
            const auto timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            auto archive = trash / std::to_string(timestamp);
            for (u32 suffix = 1; !std::fs::create_directory(archive, error) && !error; ++suffix)
                archive = trash / fmt::format("{}-{}", timestamp, suffix);
            if (error || !writeProjectFile(archive, "original.json", nlohmann::json({ { "path", relativePath.generic_string() } }).dump()))
                return false;
            std::fs::rename(path, archive / "entry", error);
            if (error) {
                showProjectFileError("hex.builtin.popup.error.project.entry.delete"_unlocalized, "hex.builtin.popup.error.project.entry.delete.details"_unlocalized, relativePath, error);
                return false;
            }

            std::vector<std::pair<prv::Provider *, std::string>> bindings;
            const auto savedAssociations = state().associations;
            for (const auto &[id, entries] : savedAssociations) {
                auto *provider = getProviderById(id);
                if (provider == nullptr)
                    continue;
                for (const auto &[typeId, associatedPath] : entries) {
                    if (!associatedPath.is_absolute() && isSameOrDescendant(associatedPath, relativePath))
                        bindings.emplace_back(provider, typeId);
                }
            }

            for (const auto &[provider, typeId] : bindings) {
                if (auto *data = FileBackedProviderDataRegistry::get(typeId); data != nullptr)
                    data->detach(provider);
            }
            // Keep missing references repairable/restorable. Editing the detached
            // value will explicitly materialize a new file instead.
            state().associations = savedAssociations;
            s_selectedEntries.erase(relativePath);
            scheduleAssociationSave();
            return true;
        }

        bool restoreLastDeletedEntryInternal() {
            if (TaskManager::getRunningTaskCount() > 0)
                return false;
            const auto archive = lastTrashedEntry();
            if (archive.empty())
                return false;
            try {
                const auto original = nlohmann::json::parse(readProjectFile(archive, "original.json"));
                const auto relativePath = std::fs::path(original.at("path").get<std::string>());
                if (!isSafeProjectPath(relativePath) || isReservedProjectPath(relativePath))
                    return false;
                const auto target = ProjectManager::getProjectRoot() / relativePath;
                std::error_code error;
                if (std::fs::exists(target, error) || error) {
                    ui::ToastError::open("hex.builtin.popup.error.project.restore_exists"_lang);
                    return false;
                }
                std::fs::create_directories(target.parent_path(), error);
                if (error)
                    return false;
                std::fs::rename(archive / "entry", target, error);
                if (error)
                    return false;
                std::fs::remove(archive / "original.json", error);
                std::fs::remove(archive, error);
                bindRegisteredData();
                s_selectedEntries = { relativePath };
                return true;
            } catch (const std::exception &error) {
                ui::ToastError::open(error.what());
                return false;
            }
        }

        void startCreatingFolder(const std::fs::path &directory) {
            s_inlineEdit = InlineEdit {
                .mode = InlineEditMode::CreateFolder,
                .directory = directory,
                .source = {},
                .typeId = {},
                .name = {}
            };
        }

        void startCreatingFile(const std::fs::path &directory, std::string typeId) {
            s_inlineEdit = InlineEdit {
                .mode = InlineEditMode::CreateFile,
                .directory = directory,
                .source = {},
                .typeId = std::move(typeId),
                .name = {}
            };
        }

        void startRenamingProjectEntry(const std::fs::path &relativePath) {
            s_inlineEdit = InlineEdit {
                .mode = InlineEditMode::Rename,
                .directory = relativePath.parent_path(),
                .source = relativePath,
                .typeId = {},
                .name = relativePath.filename().string()
            };
        }

        void commitInlineEdit() {
            if (!s_inlineEdit.has_value() || !isValidEntryName(s_inlineEdit->name)) {
                if (s_inlineEdit.has_value())
                    ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.entry.invalid_name"_lang, s_inlineEdit->name));
                return;
            }

            auto edit = std::move(*s_inlineEdit);
            s_inlineEdit.reset();
            TaskManager::doLater([edit = std::move(edit)] {
                if (edit.mode == InlineEditMode::CreateFolder) {
                    const auto relativePath = (edit.directory / edit.name).lexically_normal();
                    if (!isSafeProjectPath(relativePath) || isReservedProjectPath(relativePath))
                        return;

                    std::error_code error;
                    if (!std::fs::create_directory(ProjectManager::getProjectRoot() / relativePath, error))
                        showProjectFileError("hex.builtin.popup.error.project.entry.create_folder"_unlocalized, "hex.builtin.popup.error.project.entry.create_folder.details"_unlocalized, relativePath, error);
                } else if (edit.mode == InlineEditMode::CreateFile) {
                    auto *data = FileBackedProviderDataRegistry::get(edit.typeId);
                    if (!edit.typeId.empty() && (data == nullptr || data->getType().extensions.empty()))
                        return;

                    auto fileName = std::fs::path(edit.name);
                    if (!fileName.has_extension())
                        fileName += data == nullptr ? ".bin" : fmt::format(".{}", data->getType().extensions.front().spec);
                    const auto relativePath = (edit.directory / fileName).lexically_normal();
                    const auto path = ProjectManager::getProjectRoot() / relativePath;
                    std::error_code error;
                    if (!isSafeProjectPath(relativePath) || isReservedProjectPath(relativePath) || std::fs::exists(path, error) || error) {
                        showProjectFileError("hex.builtin.popup.error.project.entry.create_file"_unlocalized, "hex.builtin.popup.error.project.entry.create_file.details"_unlocalized, relativePath);
                        return;
                    }
                    const bool created = data != nullptr ? data->createFile(path)
                        : wolv::io::File(path, wolv::io::File::Mode::Create).writeString(std::string(1, '\0')) == 1;
                    if (!created) {
                        showProjectFileError("hex.builtin.popup.error.project.entry.create_file"_unlocalized, "hex.builtin.popup.error.project.entry.create_file.details"_unlocalized, relativePath);
                        return;
                    }
                    s_selectedEntries = { relativePath };
                    if (data != nullptr) {
                        if (auto *provider = ImHexApi::Provider::get(); provider != nullptr) {
                            if (!data->isBound(provider) && !data->hasPendingData(provider)) {
                                if (data->bind(provider, path))
                                    showAnalysisEditor(data, provider);
                            } else {
                                associateFile(provider, relativePath);
                            }
                        } else {
                            openAnalysisFile(path);
                        }
                    } else {
                        RequestOpenFile::post(path);
                    }
                } else {
                    auto fileName = std::fs::path(edit.name);
                    std::error_code error;
                    if (std::fs::is_regular_file(ProjectManager::getProjectRoot() / edit.source, error) && !fileName.has_extension())
                        fileName += edit.source.extension();
                    moveProjectEntryInternal(edit.source, edit.directory / fileName);
                }
            });
        }

        void drawInlineEditField(const char *icon, bool drawIcon = true) {
            ImGui::PushID("ProjectInlineEdit");
            if (drawIcon) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetTreeNodeToLabelSpacing());
                ImGui::TextUnformatted(icon);
                ImGui::SameLine();
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (s_inlineEdit->focus) {
                ImGui::SetKeyboardFocusHere();
                s_inlineEdit->focus = false;
            }

            ImGui::PushStyleVarY(ImGuiStyleVar_FramePadding, 0);
            const bool submitted = ImGui::InputText("##Name", s_inlineEdit->name,
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
            const bool commitAfterDeactivation = ImGui::IsItemDeactivated();
            if (ImGui::IsKeyPressed(ImGuiKey_Escape))
                s_inlineEdit.reset();
            else if (submitted || commitAfterDeactivation)
                commitInlineEdit();
            ImGui::PopStyleVar();
            ImGui::PopID();
        }

        void drawInlineCreation(const std::fs::path &directory) {
            if (!s_inlineEdit.has_value() || s_inlineEdit->mode == InlineEditMode::Rename || s_inlineEdit->directory != directory)
                return;

            if (s_inlineEdit->mode == InlineEditMode::CreateFolder) {
                drawInlineEditField(ICON_VS_FOLDER);
            } else if (s_inlineEdit->typeId.empty()) {
                drawInlineEditField(ICON_VS_FILE_BINARY);
            } else if (auto *data = FileBackedProviderDataRegistry::get(s_inlineEdit->typeId); data != nullptr) {
                drawInlineEditField(data->getType().displayIcon.c_str());
            }
        }

        void promptDeleteProjectEntry(const std::fs::path &relativePath) {
            ui::PopupQuestion::open(UntranslatedString(fmt::format("hex.builtin.popup.project.delete_entry.confirm"_lang, relativePath.generic_string())),
                [relativePath] { deleteProjectEntry(relativePath); }, [] { });
        }

        void selectEntry(const std::fs::path &path) {
            if (!ImGui::IsItemClicked())
                return;
            if (!ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeySuper)
                s_selectedEntries.clear();
            if (!s_selectedEntries.erase(path))
                s_selectedEntries.insert(path);
        }

        void copySelection(bool cut) {
            s_clipboard.clear();
            for (const auto &path : s_selectedEntries) {
                if (std::ranges::none_of(s_selectedEntries, [&](const auto &other) {
                    return path != other && isSameOrDescendant(path, other);
                }))
                    s_clipboard.push_back(path);
            }
            s_cutClipboard = cut;
        }

        void pasteEntries(const std::fs::path &directory) {
            for (const auto &source : s_clipboard) {
                const auto root = ProjectManager::getProjectRoot();
                auto destination = directory / source.filename();
                if (!isSafeProjectPath(source) || !isSafeProjectPath(destination))
                    continue;
                std::error_code error;
                if (s_cutClipboard) {
                    moveProjectEntryInternal(source, destination);
                    continue;
                }
                for (u32 suffix = 1; std::fs::exists(root / destination, error) && !error; ++suffix)
                    destination = directory / fmt::format("{}-copy-{}{}", source.stem().string(), suffix, source.extension().string());
                if (isSameOrDescendant(destination, source))
                    continue;
                if (!error)
                    std::fs::copy(root / source, root / destination,
                        std::fs::copy_options::recursive | std::fs::copy_options::skip_symlinks, error);
                if (error)
                    showProjectFileError("hex.builtin.popup.error.project.entry.move"_unlocalized,
                        "hex.builtin.popup.error.project.entry.move.details"_unlocalized, destination, error);
            }
            if (s_cutClipboard)
                s_clipboard.clear();
        }

        void drawClipboardMenu(const std::fs::path &directory) {
            if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.copy"_lang, "Ctrl+C", false, !s_selectedEntries.empty()))
                copySelection(false);
            if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.cut"_lang, "Ctrl+X", false, !s_selectedEntries.empty()))
                copySelection(true);
            if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.paste"_lang, "Ctrl+V", false, !s_clipboard.empty()))
                TaskManager::doLater([directory] { pasteEntries(directory); });
        }

        void drawCreateProjectEntryMenu(const std::fs::path &directory) {
            if (ImGui::BeginMenuEx("hex.builtin.sidebar.project.menu.new_file"_lang, ICON_VS_NEW_FILE)) {
                if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.binary_file"_lang, ICON_VS_FILE_BINARY))
                    startCreatingFile(directory, {});
                for (auto *data : FileBackedProviderDataRegistry::getTypes()) {
                    if (data->getType().extensions.empty())
                        continue;
                    if (ImGui::MenuItemEx(Lang(data->getType().displayName), data->getType().displayIcon.c_str()))
                        startCreatingFile(directory, data->getType().typeId);
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.new_folder"_lang, ICON_VS_NEW_FOLDER))
                startCreatingFolder(directory);
        }

        void removeAssociation(prv::Provider *provider, const std::string &handlerPath) {
            if (provider == nullptr)
                return;
            if (!ProjectManager::store()) {
                ui::ToastError::open("hex.builtin.popup.error.project.save"_lang);
                return;
            }

            auto &associations = state().associations;
            auto providerAssociations = associations.find(provider->getID());
            if (providerAssociations == associations.end())
                return;
            const auto association = providerAssociations->second.find(handlerPath);
            if (association == providerAssociations->second.end())
                return;

            providerAssociations->second.erase(association);
            if (providerAssociations->second.empty())
                associations.erase(providerAssociations);
            if (auto *data = FileBackedProviderDataRegistry::get(handlerPath); data != nullptr)
                data->detach(provider);
            scheduleAssociationSave();
        }

        const char *getProjectFileIcon(const std::fs::path &path) {
            if (const auto *data = getDataTypeForFile(path); data != nullptr)
                return data->getType().displayIcon.c_str();

            const auto extension = path.extension().string();
            for (const auto &[extensions, handler, icon] : ContentRegistry::FileTypeHandler::impl::getEntries()) {
                std::ignore = handler;
                if (!icon.empty() && std::ranges::contains(extensions, extension))
                    return icon.c_str();
            }
            return ICON_VS_FILE;
        }

        bool associateFile(prv::Provider *provider, const std::fs::path &relativePath) {
            auto *data = getDataTypeForFile(relativePath);
            if (provider == nullptr || data == nullptr || !isSafeProjectPath(relativePath))
                return false;

            const auto path = ProjectManager::getProjectRoot() / relativePath;
            const auto binding = data->getBinding(provider);
            if (binding.has_value() && isSameFile(*binding, path))
                return true;
            const auto apply = [id = provider->getID(), typeId = data->getType().typeId, path] {
                auto *target = getProviderById(id);
                auto *type = FileBackedProviderDataRegistry::get(typeId);
                if (target == nullptr || type == nullptr)
                    return;
                // Preserve pending analysis in its existing file before replacing it.
                if (!ProjectManager::store() || !type->bind(target, path)) {
                    ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.apply"_lang, path.string()));
                    return;
                }
                ImHexApi::Provider::setCurrentProvider(target);
                showAnalysisEditor(type, target);
            };
            ui::PopupQuestion::open("hex.builtin.popup.project.apply_analysis"_unlocalized, apply, [] {});
            return true;
        }

        void drawProjectEntryDragSource(const std::fs::path &relativePath, const char *icon) {
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
                const auto payload = relativePath.generic_string();
                ImGui::SetDragDropPayload("IMHEX_PROJECT_ENTRY", payload.c_str(), payload.size() + 1);
                ImGuiExt::TextFormatted("{} {}", icon, relativePath.generic_string());
                ImGui::EndDragDropSource();
            }
        }

        void drawProjectDirectoryDropTarget(const std::fs::path &directory) {
            if (!ImGui::BeginDragDropTarget())
                return;

            if (const auto *payload = ImGui::AcceptDragDropPayload("IMHEX_PROJECT_ENTRY"); payload != nullptr) {
                const auto source = std::fs::path(static_cast<const char *>(payload->Data));
                const auto destination = (directory / source.filename()).lexically_normal();
                if (source != destination)
                    TaskManager::doLater([source, destination] { moveProjectEntryInternal(source, destination); });
            }
            ImGui::EndDragDropTarget();
        }

        void drawProjectFile(const std::fs::path &root, const std::fs::path &path) {
            std::error_code error;
            const auto relativePath = std::fs::relative(path, root, error);
            if (error)
                return;

            ImGui::PushID(relativePath.generic_string().c_str());
            if (s_inlineEdit.has_value() && s_inlineEdit->mode == InlineEditMode::Rename && s_inlineEdit->source == relativePath) {
                drawInlineEditField(getProjectFileIcon(path));
                ImGui::PopID();
                return;
            }

            const auto label = fmt::format("{}  {}", getProjectFileIcon(path), path.filename().string());
            ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DrawLinesToNodes | ImGuiTreeNodeFlags_SpanFullWidth |
                ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                (s_selectedEntries.contains(relativePath) ? ImGuiTreeNodeFlags_Selected : 0));
            const bool fileHovered = ImGui::IsItemHovered();
            selectEntry(relativePath);

            if (fileHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (getDataTypeForFile(path) != nullptr)
                    openAnalysisFile(path);
                else
                    RequestOpenFile::post(path);
            }

            drawProjectEntryDragSource(relativePath, getProjectFileIcon(path));

            if (fileHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
            {
                if (!s_selectedEntries.contains(relativePath))
                    s_selectedEntries = { relativePath };
                ImGui::OpenPopup("ProjectFileContextMenu");
            }
            if (ImGui::BeginPopup("ProjectFileContextMenu")) {
                if (getDataTypeForFile(path) != nullptr) {
                    if (ImGui::MenuItemEx("hex.ui.common.open"_lang, ICON_VS_GO_TO_FILE))
                        openAnalysisFile(path);
                    if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.edit_external"_lang, ICON_VS_EDIT))
                        fs::openFileExternal(path);
                    if (ImGui::BeginMenu("hex.builtin.sidebar.project.menu.apply_to"_lang)) {
                        for (auto *provider : ImHexApi::Provider::getProviders()) {
                            ImGui::PushID(provider);
                            if (ImGui::MenuItem(provider->getName().c_str()))
                                associateFile(provider, relativePath);
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::Separator();
                }
                if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.rename"_lang, ICON_VS_EDIT))
                    startRenamingProjectEntry(relativePath);
                if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.delete"_lang, ICON_VS_TRASH))
                    promptDeleteProjectEntry(relativePath);
                drawClipboardMenu(relativePath.parent_path());
                ImGui::Separator();
                if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.reveal_in_file_manager"_lang, ICON_VS_FOLDER_OPENED))
                    fs::openFolderWithSelectionExternal(path);
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }

        void copyIntoProject(const std::fs::path &source, const std::fs::path &directory,
                             std::function<void(const std::fs::path &)> onCopied) {
            const auto root = ProjectManager::getProjectRoot();
            auto path = directory / source.filename();
            std::error_code error;
            std::fs::create_directories(root / directory, error);
            for (u32 suffix = 1; !error && std::fs::exists(root / path, error); ++suffix)
                path = directory / fmt::format("{}-{}{}", source.stem().string(), suffix, source.extension().string());
            if (error) {
                ui::ToastError::open(error.message());
                return;
            }
            TaskManager::createTask("hex.builtin.task.project.copy"_unlocalized, ProgressValue::None(),
                [source, root, destination = root / path, onCopied = std::move(onCopied)](Task &task) {
                    task.update();
                    std::error_code copyError;
                    std::fs::copy_file(source, destination, copyError);
                    TaskManager::doLater([root, destination, copyError, onCopied] {
                        if (ProjectManager::getProjectRoot() != root)
                            return;
                        if (copyError)
                            ui::ToastError::open(copyError.message());
                        else
                            onCopied(destination);
                    });
                });
        }

        void drawProjectDirectory(const std::fs::path &root, const std::fs::path &directory) {
            std::error_code relativeError;
            auto directoryRelativePath = std::fs::relative(directory, root, relativeError);
            if (relativeError || directory == root)
                directoryRelativePath.clear();
            drawInlineCreation(directoryRelativePath);

            std::vector<std::fs::directory_entry> entries;
            std::error_code error;
            for (std::fs::directory_iterator iterator(directory, std::fs::directory_options::skip_permission_denied, error), end; iterator != end && !error; iterator.increment(error)) {
                if (iterator->path().filename() != ProjectManager::ProjectDirectory && !iterator->is_symlink(error))
                    entries.push_back(*iterator);
            }
            std::ranges::sort(entries, [](const auto &left, const auto &right) {
                return std::pair(!left.is_directory(), left.path().filename().string()) <
                       std::pair(!right.is_directory(), right.path().filename().string());
            });

            for (const auto &entry : entries) {
                if (entry.is_directory(error)) {
                    ImGui::PushID(entry.path().string().c_str());
                    const auto relativePath = std::fs::relative(entry.path(), root, error);
                    const bool renaming = s_inlineEdit.has_value() && s_inlineEdit->mode == InlineEditMode::Rename && s_inlineEdit->source == relativePath;
                    const bool creatingChild = s_inlineEdit.has_value() && s_inlineEdit->mode != InlineEditMode::Rename && s_inlineEdit->directory == relativePath;
                    if (creatingChild)
                        ImGui::SetNextItemOpen(true);

                    bool open;
                    if (renaming) {
                        open = ImGui::TreeNodeEx("##RenamingDirectory", ImGuiTreeNodeFlags_DrawLinesToNodes | ImGuiTreeNodeFlags_OpenOnArrow, "%s", ICON_VS_FOLDER);
                        ImGui::SameLine();
                        drawInlineEditField(ICON_VS_FOLDER, false);
                    } else {
                        const auto label = fmt::format("{}  {}", ICON_VS_FOLDER, entry.path().filename().string());
                        open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DrawLinesToNodes |
                            ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanFullWidth |
                            (s_selectedEntries.contains(relativePath) ? ImGuiTreeNodeFlags_Selected : 0));
                        selectEntry(relativePath);
                    }
                    if (!renaming) {
                        drawProjectEntryDragSource(relativePath, ICON_VS_FOLDER);
                        drawProjectDirectoryDropTarget(relativePath);
                        if (ImGui::BeginPopupContextItem("##ProjectDirectoryContextMenu")) {
                            if (!s_selectedEntries.contains(relativePath))
                                s_selectedEntries = { relativePath };
                            drawCreateProjectEntryMenu(relativePath);
                            drawClipboardMenu(relativePath);
                            ImGui::Separator();
                            if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.rename"_lang, ICON_VS_EDIT))
                                startRenamingProjectEntry(relativePath);
                            if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.delete"_lang, ICON_VS_TRASH))
                                promptDeleteProjectEntry(relativePath);
                            ImGui::EndPopup();
                        }
                    }
                    if (open) {
                        drawProjectDirectory(root, entry.path());
                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                } else if (entry.is_regular_file(error)) {
                    drawProjectFile(root, entry.path());
                }
            }
        }

    }

    void resetSidebarState() {
        s_inlineEdit.reset();
        s_selectedEntries.clear();
        s_clipboard.clear();
    }

    void drawProjectSidebar() {
        if (!ProjectManager::isFolderProject())
            return;

        ImGui::BeginDisabled(TaskManager::getRunningTaskCount() > 0);
        if (ImGui::BeginChild("##ProjectTree", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
            auto &projectState = state();
            bool sidecarSaveFailed = false;
            for (auto *provider : ImHexApi::Provider::getProviders()) {
                for (const auto *data : FileBackedProviderDataRegistry::getTypes())
                    sidecarSaveFailed |= data->getPersistenceState(provider) == FileBackedProviderDataBase::PersistenceState::Error;
            }
            const bool saveFailed = !projectState.metadataSaveError.empty() || sidecarSaveFailed;
            const auto providers = ImHexApi::Provider::getProviders();
            const auto projectRoot = ProjectManager::getProjectRoot();
            const auto projectName = ProjectManager::isTemporaryProject()
                ? std::string("hex.builtin.sidebar.project.temporary"_lang.get())
                : wolv::util::toUTF8String(projectRoot.filename());
            const auto projectLabel = fmt::format("{}  {} — {}", saveFailed ? ICON_VS_WARNING : ICON_VS_PROJECT,
                "hex.builtin.sidebar.project.sources"_lang, projectName);

            const auto clearButtonLabel = "hex.builtin.sidebar.project.clean"_lang.get();
            const auto clearButtonWidth = ImGui::CalcTextSize(clearButtonLabel).x;
            const auto resetButtonLabel = "hex.builtin.sidebar.project.reset"_lang.get();
            const auto resetButtonWidth = ImGui::CalcTextSize(resetButtonLabel).x;
            const auto oldPos = ImGui::GetCursorPos();

            auto endButtonsWidth = clearButtonWidth;
            bool resetRequested = false;
            if (ProjectManager::isTemporaryProject()) {
                endButtonsWidth += resetButtonWidth + ImGui::GetStyle().FramePadding.x * 3.0f;

                ImGui::SetCursorPosX(ImGui::GetContentRegionAvail().x - resetButtonWidth);
                resetRequested = ImGui::Button(resetButtonLabel);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", "hex.builtin.sidebar.project.reset.tooltip"_lang.get());
                }
                ImGui::SetCursorPos(oldPos);
            }

            ImGui::SetCursorPosX(ImGui::GetContentRegionAvail().x - endButtonsWidth);
            const auto clearRequested = ImGui::Button(clearButtonLabel);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", "hex.builtin.sidebar.project.clean.tooltip"_lang.get());
            }
            ImGui::SetCursorPos(oldPos);

            const auto cursorPos = ImGui::GetCursorScreenPos();
            const auto availableRegion = ImGui::GetContentRegionAvail();
            const auto remainingWidth = availableRegion.x - endButtonsWidth - ImGui::GetStyle().FramePadding.x * 3.0f;
            ImGui::PushClipRect(cursorPos, ImVec2(cursorPos.x + remainingWidth, availableRegion.y), true);
            ImGui::SetNextItemOpen(true, ImGuiCond_Once);
            const bool projectOpen = ImGui::TreeNodeEx("##Project",
                ImGuiTreeNodeFlags_DrawLinesToNodes | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_FramePadding,
                "%s", projectLabel.c_str());

            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                if (saveFailed)
                    ImGui::SetTooltip("%s\n\n%s", "hex.builtin.sidebar.project.save_error_hint"_lang.get(),
                        projectState.metadataSaveError.empty() ? projectRoot.string().c_str() : projectState.metadataSaveError.c_str());
                else
                    ImGui::SetTooltip("%s", projectRoot.string().c_str());
            }
            if (ImGui::BeginPopupContextItem("##ProjectContextMenu")) {
                if (saveFailed && ImGui::MenuItemEx("hex.builtin.sidebar.project.retry"_lang, ICON_VS_REFRESH))
                    TaskManager::doLater([] { ProjectManager::store(); });
                if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.reveal_in_file_manager"_lang, ICON_VS_FOLDER_OPENED))
                    fs::openFolderExternal(projectRoot);
                ImGui::EndPopup();
            }
            ImGui::PopClipRect();

            std::unordered_set<u32> providersToRemove;

            if (clearRequested || resetRequested) {
                // only handle project state providers as the open providers are assumed to always exist
                for (const auto id : projectState.projectProviderIds) {
                    auto *provider = getProviderById(id);
                    if (provider != nullptr)
                        continue; // it's open, it exists

                    const auto providerPath = getProviderPath(id);
                    if (providerPath.has_value() && (resetRequested || !wolv::io::fs::exists(*providerPath)))
                        providersToRemove.emplace(id);
                }
            }

            if (projectOpen) {
                std::optional<u32> providerToOpen;
                std::optional<u32> providerToReplace;
                std::optional<u32> providerToClose;

                std::set<u32> openProviderIds;
                for (auto *provider : providers) {
                    openProviderIds.insert(provider->getID());
                    if (!canPersistProvider(provider))
                        continue;
                    const bool partOfProject = projectState.projectProviderIds.contains(provider->getID());

                    ImGui::PushID(provider);
                    const auto associations = projectState.associations.find(provider->getID());
                    const bool hasAssociations = associations != projectState.associations.end() && !associations->second.empty();
                    auto flags = ImGuiTreeNodeFlags_DrawLinesToNodes | ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_OpenOnArrow;
                    if (provider == ImHexApi::Provider::get())
                        flags |= ImGuiTreeNodeFlags_Selected;
                    if (!hasAssociations)
                        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

                    const auto *picker = dynamic_cast<prv::IProviderFilePicker *>(provider);
                    std::fs::path relativePath;
                    const bool linked = picker != nullptr && !isPathInProject(picker->getPickedPath(), projectRoot, relativePath);
                    const auto providerLabel = fmt::format("{}  {}", provider->getIcon(), provider->getName());
                    const bool open = ImGui::TreeNodeEx("##Provider", flags, "%s", providerLabel.c_str());
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                        if (!partOfProject)
                            ImGui::SetTooltip("%s\n%s", picker != nullptr ? picker->getPickedPath().string().c_str() : provider->getName().c_str(),
                                "hex.builtin.sidebar.project.session_only"_lang.get());
                        else if (picker != nullptr)
                            ImGui::SetTooltip("%s", picker->getPickedPath().string().c_str());
                    }
                    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
                        s_selectedEntries.clear();
                        ImHexApi::Provider::setCurrentProvider(provider);
                    }
                    if (ImGui::BeginPopupContextItem("##ProviderContextMenu")) {
                        if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.copy_into_project"_lang, nullptr, false, linked)) {
                            TaskManager::doLater([id = provider->getID()] {
                                auto *target = getProviderById(id);
                                auto *file = dynamic_cast<prv::IProviderFilePicker *>(target);
                                if (target == nullptr || file == nullptr)
                                    return;
                                if (target->isDataDirty()) {
                                    ui::ToastError::open("hex.builtin.popup.error.project.entry.save_before_move"_lang);
                                    return;
                                }
                                if (!ProjectManager::store())
                                    return;
                                const auto originalPath = file->getPickedPath();
                                copyIntoProject(originalPath, "sources", [id, originalPath](const auto &path) {
                                    auto *source = getProviderById(id);
                                    auto *picker = dynamic_cast<prv::IProviderFilePicker *>(source);
                                    if (picker == nullptr || picker->getPickedPath() != originalPath || source->isDataDirty()) {
                                        ui::ToastWarning::open("hex.builtin.popup.project.copy.changed"_lang);
                                        return;
                                    }
                                    if (picker != nullptr && picker->relocateFile(path)) {
                                        snapshotProviderSettings(source);
                                        scheduleProviderMetadataSave(id);
                                    } else {
                                        ui::ToastError::open("hex.builtin.popup.error.project.save"_lang);
                                    }
                                });
                            });
                        }
                        if (partOfProject) {
                            if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.remove_from_project"_lang, ICON_VS_TRASH))
                                providersToRemove.emplace(provider->getID());
                        } else {
                            if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.add_to_project"_lang, ICON_VS_ADD)) {
                                projectState.projectProviderIds.insert(provider->getID());
                                scheduleProviderMetadataSave(provider->getID(), true);
                            }
                        }

                        if (ImGui::MenuItemEx("hex.ui.common.close"_lang, ICON_VS_CLOSE))
                            providerToClose = provider->getID();
                        ImGui::EndPopup();
                    }
                    if (ImGui::BeginDragDropTarget()) {
                        if (const auto *payload = ImGui::AcceptDragDropPayload("IMHEX_PROJECT_ENTRY"); payload != nullptr) {
                            const auto droppedPath = std::fs::path(static_cast<const char *>(payload->Data));
                            associateFile(provider, droppedPath);
                        }
                        ImGui::EndDragDropTarget();
                    }

                    if (open && hasAssociations) {
                        std::optional<std::string> associationToRemove;
                        for (const auto &[handlerPath, filePath] : associations->second) {
                            ImGui::PushID(handlerPath.c_str());
                            const auto absolutePath = filePath.is_absolute() ? filePath : projectRoot / filePath;
                            std::error_code error;
                            auto *data = FileBackedProviderDataRegistry::get(handlerPath);
                            const bool missing = !std::fs::is_regular_file(absolutePath, error);
                            const bool failed = data != nullptr && data->getPersistenceState(provider) == FileBackedProviderDataBase::PersistenceState::Error;
                            const bool unavailable = data == nullptr || !data->isBound(provider);
                            const bool pending = data != nullptr && data->hasPendingData(provider);
                            const auto label = fmt::format("{}  {}", missing || failed || unavailable ? ICON_TA_FILE_BROKEN : getProjectFileIcon(filePath),
                                filePath.filename().string());
                            // Persistence changes must not change the row's identity or layout.
                            ImGui::TreeNodeEx("##Association", ImGuiTreeNodeFlags_DrawLinesToNodes | ImGuiTreeNodeFlags_SpanFullWidth |
                                ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s", label.c_str());
                            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                                const char *status = missing ? "hex.builtin.sidebar.project.missing"_lang.get() :
                                    failed ? "hex.builtin.sidebar.project.save_failed"_lang.get() :
                                    unavailable ? "hex.builtin.sidebar.project.source_unavailable"_lang.get() :
                                    pending ? "hex.builtin.sidebar.project.pending"_lang.get() : "";
                                ImGui::SetTooltip("%s%s%s", absolutePath.string().c_str(), *status == '\0' ? "" : "\n", status);
                            }
                            if (!missing && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                                if (!showAnalysisEditor(data, provider))
                                    fs::openFileExternal(absolutePath);
                            }
                            if (ImGui::BeginPopupContextItem()) {
                                if (ImGui::MenuItem("hex.ui.common.open"_lang, nullptr, false, !missing)) {
                                    if (!showAnalysisEditor(data, provider))
                                        fs::openFileExternal(absolutePath);
                                }
                                if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.copy_into_project"_lang, nullptr, false, filePath.is_absolute() && !missing)) {
                                    TaskManager::doLater([id = provider->getID(), typeId = handlerPath, absolutePath] {
                                        auto *target = getProviderById(id);
                                        if (target == nullptr || !ProjectManager::store())
                                            return;
                                        copyIntoProject(absolutePath, "analysis", [id, typeId, absolutePath](const auto &path) {
                                            auto *source = getProviderById(id);
                                            auto *data = FileBackedProviderDataRegistry::get(typeId);
                                            if (source == nullptr || data == nullptr ||
                                                data->getBinding(source) != absolutePath || data->hasPendingData(source)) {
                                                ui::ToastWarning::open("hex.builtin.popup.project.copy.changed"_lang);
                                                return;
                                            }
                                            if (!data->bind(source, path))
                                                ui::ToastError::open("hex.builtin.popup.error.project.save"_lang);
                                        });
                                    });
                                }
                                if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.edit_external"_lang, nullptr, false, !missing))
                                    fs::openFileExternal(absolutePath);
                                if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.reveal_in_file_manager"_lang, nullptr, false, !missing))
                                    fs::openFolderWithSelectionExternal(absolutePath);
                                if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.locate"_lang, nullptr, false, data != nullptr)) {
                                    const auto id = provider->getID();
                                    const auto typeId = handlerPath;
                                    const auto filters = data->getType().extensions;
                                    TaskManager::doLater([id, typeId, filters] {
                                        fs::openFileBrowser(fs::DialogMode::Open, filters, [id, typeId](const auto &path) {
                                            if (auto *target = getProviderById(id); target != nullptr) {
                                                if (!ProjectManager::store() || !FileBackedProviderDataRegistry::bind(target, typeId, path))
                                                    ui::ToastError::open("hex.builtin.popup.error.project.save"_lang);
                                            }
                                        });
                                    });
                                }
                                if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.remove_from_provider"_lang, ICON_VS_DEBUG_DISCONNECT))
                                    associationToRemove = handlerPath;
                                ImGui::EndPopup();
                            }
                            ImGui::PopID();
                        }
                        ImGui::TreePop();
                        if (associationToRemove.has_value())
                            removeAssociation(provider, *associationToRemove);
                    }
                    ImGui::PopID();
                }

                for (const auto id : projectState.projectProviderIds) {
                    if (openProviderIds.contains(id))
                        continue;

                    ImGui::PushID(id);
                    const auto info = getStoredProviderDisplayInfo(id);
                    const bool failed = projectState.failedProviderIds.contains(id);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    ImGui::TreeNodeEx("##ClosedProvider", ImGuiTreeNodeFlags_DrawLinesToNodes | ImGuiTreeNodeFlags_SpanFullWidth |
                        ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s  %s",
                        failed ? ICON_TA_FILE_BROKEN : info.icon, info.name.c_str());
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                        ImGui::SetTooltip("%s\n%s", info.name.c_str(), failed ?
                            "hex.builtin.sidebar.project.source_unavailable"_lang.get() :
                            "hex.builtin.sidebar.project.source_closed"_lang.get());
                    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                        providerToOpen = id;
                    if (ImGui::BeginPopupContextItem("##ClosedProviderContextMenu")) {
                        if (ImGui::MenuItemEx("hex.ui.common.open"_lang, ICON_VS_GO_TO_FILE))
                            providerToOpen = id;
                        if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.update_source"_lang, ICON_VS_REPLACE))
                            providerToReplace = id;
                        if (ImGui::MenuItemEx("hex.builtin.sidebar.project.menu.remove_from_project"_lang, ICON_VS_TRASH))
                            providersToRemove.emplace(id);
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }

                if (providerToOpen.has_value()) {
                    TaskManager::doLater([id = *providerToOpen] {
                        if (const auto result = openStoredProjectProvider(id); result.isFailure())
                            ui::ToastError::open(fmt::format("hex.builtin.provider.error.open"_lang, result.getErrorMessage()));
                    });
                }
                if (providerToReplace.has_value()) {
                    TaskManager::doLater([id = *providerToReplace] {
                        if (!reopenProviderWithNewSettings(id))
                            ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.provider.open"_lang, getStoredProviderName(id)));
                    });
                }

                if (providerToClose.has_value())
                    TaskManager::doLater([id = *providerToClose] { ImHexApi::Provider::remove(getProviderById(id)); });

                ImGui::TreePop();
            }

            if (!providersToRemove.empty()) {
                for(const auto providerToRemove : providersToRemove)
                    TaskManager::doLater([id = providerToRemove] { removeProviderFromProject(id); });
            }

            ImGui::SetNextItemOpen(true, ImGuiCond_Once);
            if (s_inlineEdit.has_value() && s_inlineEdit->mode != InlineEditMode::Rename && s_inlineEdit->directory.empty())
                ImGui::SetNextItemOpen(true);
            const auto filesLabel = fmt::format("{}  {}", ICON_VS_ROOT_FOLDER, "hex.builtin.sidebar.project.files"_lang);
            const bool filesOpen = ImGui::TreeNodeEx("##ProjectFiles", ImGuiTreeNodeFlags_DrawLinesToNodes |
                ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanFullWidth, "%s", filesLabel.c_str());
            drawProjectDirectoryDropTarget({});
            if (ImGui::BeginPopupContextItem("##ProjectFilesContextMenu")) {
                drawCreateProjectEntryMenu({});
                drawClipboardMenu({});
                if (ImGui::MenuItem("hex.builtin.sidebar.project.menu.restore_deleted"_lang, nullptr, false, !lastTrashedEntry().empty()))
                    TaskManager::doLater([] { restoreLastDeletedEntryInternal(); });
                ImGui::EndPopup();
            }
            if (filesOpen) {
                drawProjectDirectory(ProjectManager::getProjectRoot(), ProjectManager::getProjectRoot());
                ImGui::TreePop();
            }
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !s_inlineEdit.has_value() && !ImGui::GetIO().WantTextInput) {
                const bool control = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper;
                if (ImGui::IsKeyPressed(ImGuiKey_F2) && s_selectedEntries.size() == 1)
                    startRenamingProjectEntry(*s_selectedEntries.begin());
                if (ImGui::IsKeyPressed(ImGuiKey_Delete) && !s_selectedEntries.empty()) {
                    const auto selected = s_selectedEntries;
                    ui::PopupQuestion::open("hex.builtin.popup.project.trash_selection"_unlocalized, [selected] {
                        for (const auto &entry : selected) {
                            if (std::ranges::none_of(selected, [&](const auto &other) {
                                return entry != other && isSameOrDescendant(entry, other);
                            }))
                                deleteProjectEntry(entry);
                        }
                    }, [] {});
                }
                if (control && ImGui::IsKeyPressed(ImGuiKey_C))
                    copySelection(false);
                if (control && ImGui::IsKeyPressed(ImGuiKey_X))
                    copySelection(true);
                if (control && ImGui::IsKeyPressed(ImGuiKey_V) && !s_clipboard.empty()) {
                    std::fs::path directory;
                    if (s_selectedEntries.size() == 1) {
                        directory = *s_selectedEntries.begin();
                        std::error_code error;
                        if (!std::fs::is_directory(projectRoot / directory, error))
                            directory = directory.parent_path();
                    }
                    TaskManager::doLater([directory] { pasteEntries(directory); });
                }
            }
        }
        ImGui::EndChild();
        ImGui::EndDisabled();
    }

}

namespace hex::plugin::builtin::project {

    bool moveProjectEntry(const std::filesystem::path &source, const std::filesystem::path &destination) {
        return impl::moveProjectEntryInternal(source, destination);
    }

    bool trashProjectEntry(const std::filesystem::path &path) {
        return impl::deleteProjectEntry(path);
    }

    bool restoreLastDeletedEntry() {
        return impl::restoreLastDeletedEntryInternal();
    }

}
