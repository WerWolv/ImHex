#include <content/project/internal.hpp>

#include <content/project.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <limits>
#include <optional>

#include <hex/api/content_registry/provider.hpp>
#include <hex/api/events/events_provider.hpp>
#include <hex/api/imhex_api/provider.hpp>
#include <hex/api/localization_manager.hpp>
#include <hex/api/project_manager.hpp>
#include <hex/api/task_manager.hpp>
#include <hex/helpers/fmt.hpp>
#include <hex/helpers/logger.hpp>
#include <hex/providers/file_backed_provider_data.hpp>
#include <hex/providers/provider.hpp>

#include <fonts/vscode_icons.hpp>
#include <toasts/toast_notification.hpp>

#include <wolv/io/file.hpp>
#include <wolv/utils/guards.hpp>
#include <wolv/utils/string.hpp>

#include <nlohmann/json.hpp>

namespace hex::plugin::builtin::project::impl {

    std::string getProviderName(const nlohmann::json &descriptor) {
        if (const auto settings = descriptor.find("settings"); settings != descriptor.end() && settings->is_object()) {
            for (const auto *key : { "displayName", "name" }) {
                if (const auto value = settings->find(key); value != settings->end() && value->is_string() && !value->empty())
                    return value->get<std::string>();
            }

            if (const auto path = settings->find("path"); path != settings->end() && path->is_string() && !path->empty())
                return wolv::util::toUTF8String(std::fs::path(path->get<std::string>()).filename());
        }

        if (const auto type = descriptor.find("type"); type != descriptor.end() && type->is_string())
            return Lang(type->get<std::string>());

        return "hex.builtin.sidebar.project.provider_fallback"_lang;
    }

    std::optional<std::fs::path> getProviderPath(const nlohmann::json &descriptor) {
        // hacky way to get the file provider "path", needs to be abstracted
        const auto providerType = UnlocalizedString(descriptor.at("type").get<std::string>());
        if (providerType != "hex.builtin.provider.file"_unlocalized)
            return std::nullopt;

        if (const auto settings = descriptor.find("settings"); settings != descriptor.end() && settings->is_object()) {
            if (const auto path = settings->find("path"); path != settings->end() && path->is_string() && !path->empty()){
                if (auto projectPath = ProjectManager::getProjectRoot(); !projectPath.empty()) {
                    try {
                        return std::fs::weakly_canonical(projectPath / path->get<std::string>());
                    } catch (const std::fs::filesystem_error &) {
                        return std::nullopt;
                    }
                }
            }
        }

        return std::nullopt;
    }

    std::optional<std::fs::path> getProviderPath(u32 id) {
        const auto &settings = state().projectProviderSettings;
        const auto storedSettings = settings.find(id);
        if (storedSettings == settings.end())
            return std::nullopt;

        try {
            return getProviderPath(nlohmann::json::parse(storedSettings->second));
        } catch (const std::exception &) {
            return std::nullopt;
        }
    }

    std::string getStoredProviderName(u32 id) {
        const auto &settings = state().projectProviderSettings;
        const auto storedSettings = settings.find(id);
        if (storedSettings == settings.end())
            return "hex.builtin.sidebar.project.provider_fallback"_lang;

        try {
            return getProviderName(nlohmann::json::parse(storedSettings->second));
        } catch (const std::exception &) {
            return "hex.builtin.sidebar.project.provider_fallback"_lang;
        }
    }

    bool canPersistProvider(const prv::Provider *provider) {
        return provider != nullptr && provider->isSavableAsRecent();
    }

    bool canPersistProvider(const nlohmann::json &descriptor) {
        try {
            const auto providerType = UnlocalizedString(descriptor.at("type").get<std::string>());
            const auto provider = ContentRegistry::Provider::impl::create(providerType);
            if (provider == nullptr)
                return true;
            if (!canPersistProvider(provider.get()))
                return false;
            provider->loadSettings(descriptor.at("settings"));
            return canPersistProvider(provider.get());
        } catch (const std::exception &) {
            return true;
        }
    }

    void snapshotProviderSettings(prv::Provider *provider) {
        if (!canPersistProvider(provider))
            return;
        try {
            state().projectProviderSettings[provider->getID()] = nlohmann::json({
                { "type", provider->getTypeName() },
                { "settings", provider->storeSettings({}) }
            }).dump(4);
        } catch (const std::exception &error) {
            log::warn("Failed to snapshot project provider {}: {}", provider->getID(), error.what());
        }
    }

    prv::Provider *getProviderById(u32 id) {
        const auto providers = ImHexApi::Provider::getProviders();
        const auto provider = std::ranges::find_if(providers, [id](const auto *entry) {
            return entry->getID() == id;
        });
        return provider == providers.end() ? nullptr : *provider;
    }

    namespace {

        using ProjectSaveClock = std::chrono::steady_clock;
        constexpr auto ProjectSaveDelay = std::chrono::seconds(1);

        struct ProjectMetadataSnapshot {
            std::fs::path root;
            ProviderSettings providerSettings;
            std::set<u32> removedProviderIds;
            std::optional<std::string> providerManifest;
            std::optional<std::string> associations;
        };

        std::optional<ProjectSaveClock::time_point> s_projectSaveDeadline;
        std::atomic<u64> s_projectSaveGeneration = 0;
        bool s_projectSaveInProgress = false;
        std::mutex s_projectStorageMutex;

        std::string getProviderFileStem(prv::Provider *provider) {
            auto name = provider->getName();
            for (auto &character : name) {
                const auto value = static_cast<unsigned char>(character);
                if (!std::isalnum(value) && character != '-' && character != '_')
                    character = '-';
            }
            if (name.empty())
                name = "provider";
            return fmt::format("{}-{}", name, provider->getID());
        }

        void removeProviderForProjectLoad(prv::Provider *provider) {
            ImHexApi::Provider::remove(provider, true);
        }

        std::optional<ProjectMetadataSnapshot> createProjectMetadataSnapshot() {
            auto &projectState = state();
            if (projectState.loadingProject || projectState.storingProject || !ProjectManager::isFolderProject())
                return std::nullopt;

            ProjectMetadataSnapshot snapshot {
                .root = ProjectManager::getProjectRoot(),
                .providerSettings = {},
                .removedProviderIds = projectState.removedProviderSettings,
                .providerManifest = std::nullopt,
                .associations = std::nullopt
            };
            auto providerIds = projectState.projectProviderIds;
            auto closedProviderIds = projectState.closedProjectProviderIds;

            try {
                for (const auto id : projectState.dirtyProviderSettings) {
                    if (!providerIds.contains(id))
                        continue;
                    bool excluded = false;
                    if (const auto *provider = getProviderById(id); provider != nullptr) {
                        excluded = !canPersistProvider(provider);
                        if (!excluded && !isProviderReplacement(provider)) {
                            snapshot.providerSettings[id] = nlohmann::json({
                                { "type", provider->getTypeName() },
                                { "settings", provider->storeSettings({}) }
                            }).dump(4);
                        }
                    } else if (const auto settings = projectState.projectProviderSettings.find(id);
                               settings != projectState.projectProviderSettings.end()) {
                        excluded = !canPersistProvider(nlohmann::json::parse(settings->second));
                        if (!excluded)
                            snapshot.providerSettings[id] = settings->second;
                    }
                    if (excluded)
                        snapshot.removedProviderIds.insert(id);
                }
                for (const auto id : snapshot.removedProviderIds) {
                    providerIds.erase(id);
                    closedProviderIds.erase(id);
                    snapshot.providerSettings.erase(id);
                }

                if (projectState.providerManifestDirty || !snapshot.removedProviderIds.empty()) {
                    snapshot.providerManifest = serializeProviderManifest(providerIds, closedProviderIds);
                }
                if (projectState.associationsDirty || !snapshot.removedProviderIds.empty()) {
                    snapshot.associations = serializeAssociations(providerIds);
                }
            } catch (const std::exception &error) {
                log::error("Failed to prepare project autosave: {}", error.what());
                return std::nullopt;
            }

            return snapshot;
        }

        bool writeProjectMetadataSnapshot(const ProjectMetadataSnapshot &snapshot) {
            const auto basePath = std::fs::path(ProjectManager::ProjectDirectory) / "providers";
            for (const auto &[id, settings] : snapshot.providerSettings) {
                if (!writeProjectFile(snapshot.root, basePath / fmt::format("{}.json", id), settings))
                    return false;
            }
            if (snapshot.associations.has_value() &&
                !writeProjectFile(snapshot.root, projectSettingsPath(), *snapshot.associations))
                return false;
            if (snapshot.providerManifest.has_value() &&
                !writeProjectFile(snapshot.root, basePath / "providers.json", *snapshot.providerManifest))
                return false;
            for (const auto id : snapshot.removedProviderIds) {
                std::error_code error;
                std::fs::remove(snapshot.root / basePath / fmt::format("{}.json", id), error);
                if (error)
                    return false;
            }
            return true;
        }

    }

    void bindRegisteredData() {
        const auto root = ProjectManager::getProjectRoot();
        const auto &associations = state().associations;
        for (auto *provider : ImHexApi::Provider::getProviders()) {
            const auto providerAssociations = associations.find(provider->getID());
            if (providerAssociations == associations.end())
                continue;

            for (const auto &[typeId, relativePath] : providerAssociations->second) {
                const auto path = relativePath.is_absolute() ? relativePath : root / relativePath;
                std::error_code error;
                const auto *data = FileBackedProviderDataRegistry::get(typeId);
                if (data != nullptr && !data->isBound(provider) && std::fs::is_regular_file(path, error) && !error)
                    std::ignore = FileBackedProviderDataRegistry::bind(provider, typeId, path);
            }
        }
    }

    bool materializeRegisteredData() {
        const auto root = ProjectManager::getProjectRoot();
        auto &projectState = state();
        bool associationsChanged = false;
        bool success = true;
        for (auto *provider : ImHexApi::Provider::getProviders()) {
            for (auto *data : FileBackedProviderDataRegistry::getTypes()) {
                const auto &type = data->getType();
                if (const auto binding = data->getBinding(provider); binding.has_value()) {
                    const auto associations = projectState.associations.find(provider->getID());
                    if (associations != projectState.associations.end() && associations->second.contains(type.typeId))
                        continue;
                    std::fs::path path;
                    if (!isPathInProject(*binding, root, path))
                        path = std::fs::absolute(*binding).lexically_normal();
                    auto &stored = projectState.associations[provider->getID()][type.typeId];
                    if (stored != path) {
                        stored = std::move(path);
                        associationsChanged = true;
                    }
                    continue;
                }
                const auto associations = projectState.associations.find(provider->getID());
                if (!data->hasPendingData(provider) || type.extensions.empty() ||
                    (associations != projectState.associations.end() && associations->second.contains(type.typeId)))
                    continue;

                const auto extension = type.extensions.front().spec;
                const auto stem = getProviderFileStem(provider);
                const auto directory = std::fs::path("analysis");
                auto relativePath = directory / fmt::format("{}.{}", stem, extension);
                std::error_code error;
                std::fs::create_directories(root / directory, error);
                if (error) {
                    success = false;
                    continue;
                }
                for (u32 index = 2; std::fs::exists(root / relativePath, error) && !error; ++index)
                    relativePath = directory / fmt::format("{}-{}.{}", stem, index, extension);
                if (error) {
                    success = false;
                    continue;
                }
                if (data->bind(provider, root / relativePath)) {
                    projectState.associations[provider->getID()][type.typeId] = relativePath;
                    associationsChanged = true;
                } else {
                    success = false;
                }
            }
        }
        if (associationsChanged)
            projectState.associationsDirty = true;
        return success;
    }

    prv::Provider::OpenResult openStoredProjectProvider(u32 id) {
        if (auto *provider = getProviderById(id); provider != nullptr) {
            ImHexApi::Provider::setCurrentProvider(provider);
            return {};
        }

        auto &projectState = state();
        projectState.failedProviderIds.insert(id);
        const auto storedSettings = projectState.projectProviderSettings.find(id);
        if (storedSettings == projectState.projectProviderSettings.end())
            return prv::Provider::OpenResult::failure(fmt::format("Project data source '{}' has no stored settings", getStoredProviderName(id)));

        projectState.providerOpenAttempts.insert(id);
        auto finishOpenAttempt = SCOPE_GUARD { projectState.providerOpenAttempts.erase(id); };

        try {
            const auto providerSettings = nlohmann::json::parse(storedSettings->second);
            const auto providerType = UnlocalizedString(providerSettings.at("type").get<std::string>());
            auto provider = ImHexApi::Provider::createProvider(providerType, true, true);
            if (provider == nullptr)
                return prv::Provider::OpenResult::failure(fmt::format("Failed to create provider of type {}", providerType.get()));

            provider->setID(id);
            provider->loadSettings(providerSettings.at("settings"));
            const auto result = provider->open();
            if (result.isFailure() || result.isRedirecting() || !provider->isAvailable() || !provider->isReadable()) {
                removeProviderForProjectLoad(provider.get());
                return prv::Provider::OpenResult::failure(fmt::format("Failed to open data source {}", getStoredProviderName(id)));
            }

            EventProviderOpened::post(provider.get());
            projectState.failedProviderIds.erase(id);
            bindRegisteredData();
            return {};
        } catch (const std::exception &error) {
            log::warn("Failed to reopen project provider {}: {}", id, error.what());
            if (auto *provider = getProviderById(id); provider != nullptr)
                removeProviderForProjectLoad(provider);
            return prv::Provider::OpenResult::failure(fmt::format("Failed to open data source {}: {}", getStoredProviderName(id), error.what()));
        }
    }

    bool isSameFile(const std::fs::path &left, const std::fs::path &right) {
        std::error_code error;
        return std::fs::equivalent(left, right, error) && !error;
    }

    std::optional<u32> findClosedProviderForPath(const std::fs::path &path) {
        if (!ProjectManager::isFolderProject())
            return std::nullopt;

        const auto &projectState = state();
        for (const auto id : projectState.closedProjectProviderIds) {
            const auto settings = projectState.projectProviderSettings.find(id);
            if (settings == projectState.projectProviderSettings.end())
                continue;

            try {
                const auto descriptor = nlohmann::json::parse(settings->second);
                const auto providerType = UnlocalizedString(descriptor.at("type").get<std::string>());
                const auto provider = ContentRegistry::Provider::impl::create(providerType);
                auto *filePicker = provider == nullptr ? nullptr : dynamic_cast<prv::IProviderFilePicker *>(provider.get());
                if (filePicker == nullptr)
                    continue;

                provider->loadSettings(descriptor.at("settings"));
                if (isSameFile(filePicker->getPickedPath(), path))
                    return id;
            } catch (const std::exception &exception) {
                log::warn("Failed to inspect closed project provider {}: {}", id, exception.what());
            }
        }

        return std::nullopt;
    }

    bool isProviderReplacement(const prv::Provider *provider) {
        return state().providerReplacements.contains(provider);
    }

    StoredProviderDisplayInfo getStoredProviderDisplayInfo(u32 id) {
        StoredProviderDisplayInfo result { .name = getStoredProviderName(id), .icon = ICON_VS_FILE_BINARY };
        const auto &settings = state().projectProviderSettings;
        const auto storedSettings = settings.find(id);
        if (storedSettings == settings.end())
            return result;

        try {
            const auto providerSettings = nlohmann::json::parse(storedSettings->second);
            const auto providerType = providerSettings.at("type").get<std::string>();
            for (const auto &entry : ContentRegistry::Provider::impl::getEntries()) {
                if (entry.unlocalizedName.get() == providerType) {
                    result.icon = entry.icon;
                    break;
                }
            }
        } catch (const std::exception &) {
        }
        return result;
    }

    std::string serializeProviderManifest(const std::set<u32> &providerIds, const std::set<u32> &closedProviderIds) {
        std::vector<u32> orderedIds;
        for (const auto id : state().providerTabOrder) {
            if (providerIds.contains(id) && !std::ranges::contains(orderedIds, id))
                orderedIds.push_back(id);
        }
        for (const auto *provider : ImHexApi::Provider::getProviders()) {
            if (providerIds.contains(provider->getID()) && !std::ranges::contains(orderedIds, provider->getID()))
                orderedIds.push_back(provider->getID());
        }
        for (const auto id : providerIds) {
            if (!std::ranges::contains(orderedIds, id))
                orderedIds.push_back(id);
        }
        nlohmann::json manifest {
            { "providers", orderedIds },
            { "closedProviders", closedProviderIds }
        };
        if (const auto *active = ImHexApi::Provider::get(); active != nullptr && providerIds.contains(active->getID()))
            manifest["activeProvider"] = active->getID();
        return manifest.dump(4);
    }

    std::optional<ProviderManifest> readProviderManifest(const std::fs::path &root, bool showError) {
        const auto basePath = std::fs::path(ProjectManager::ProjectDirectory) / "providers";
        try {
            const auto manifest = nlohmann::json::parse(readProjectFile(root, basePath / "providers.json"));
            auto providerIds = manifest.at("providers").get<std::vector<u32>>();
            auto closedProviderIds = manifest.at("closedProviders").get<std::vector<u32>>();

            const std::set<u32> providerIdSet(providerIds.begin(), providerIds.end());
            const std::set<u32> closedProviderIdSet(closedProviderIds.begin(), closedProviderIds.end());
            if (providerIdSet.size() != providerIds.size() || closedProviderIdSet.size() != closedProviderIds.size())
                throw std::runtime_error("Project data source manifest contains duplicate entries");
            if (std::ranges::any_of(providerIds, [](u32 id) { return id >= std::numeric_limits<u32>::max() - 1; }))
                throw std::runtime_error("Project data source manifest contains an invalid entry");
            if (!std::ranges::all_of(closedProviderIdSet, [&providerIdSet](u32 id) { return providerIdSet.contains(id); }))
                throw std::runtime_error("Closed provider is not part of the project");

            std::optional<u32> activeProvider;
            if (manifest.contains("activeProvider")) {
                activeProvider = manifest.at("activeProvider").get<u32>();
                if (!providerIdSet.contains(*activeProvider))
                    throw std::runtime_error("Active data source is not part of the project");
            }
            return ProviderManifest { std::move(providerIds), std::move(closedProviderIds), activeProvider };
        } catch (const std::exception &error) {
            log::error("Failed to load project provider manifest at {}: {}", root.string(), error.what());
            if (showError)
                ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.load"_lang, error.what()));
            return std::nullopt;
        }
    }

    bool loadProviders(const std::fs::path &root) {
        const auto basePath = std::fs::path(ProjectManager::ProjectDirectory) / "providers";
        auto manifest = readProviderManifest(root, true);
        if (!manifest.has_value())
            return false;
        const auto &providerIds = manifest->providerIds;
        state().providerTabOrder = providerIds;
        const std::set<u32> closedProviderIds(manifest->closedProviderIds.begin(), manifest->closedProviderIds.end());
        auto &projectState = state();

        projectState.projectProviderIds.clear();
        projectState.failedProviderIds.clear();
        projectState.metadataSaveError.clear();
        projectState.closedProjectProviderIds.clear();
        projectState.projectProviderSettings.clear();
        projectState.dirtyProviderSettings.clear();
        projectState.removedProviderSettings.clear();
        projectState.providerManifestDirty = false;
        projectState.associationsDirty = false;

        if (providerIds.empty())
            return true;

        for (const auto id : providerIds) {
            try {
                auto serializedSettings = readProjectFile(root, basePath / fmt::format("{}.json", id));
                const auto providerSettings = nlohmann::json::parse(std::move(serializedSettings));
                if (!canPersistProvider(providerSettings))
                    continue;

                projectState.projectProviderIds.insert(id);
                if (closedProviderIds.contains(id))
                    projectState.closedProjectProviderIds.insert(id);
                projectState.projectProviderSettings[id] = providerSettings.dump(4);
                prv::Provider::reserveID(id);

                const auto providerType = UnlocalizedString(providerSettings.at("type").get<std::string>());
                if (projectState.closedProjectProviderIds.contains(id))
                    continue;

                auto provider = ImHexApi::Provider::createProvider(providerType, true, false);
                if (provider == nullptr) {
                    log::warn("Failed to create project provider {} (name: {}; type: {})", id, getProviderName(providerSettings), providerType.get());
                    continue;
                }

                provider->setID(id);
                provider->loadSettings(providerSettings.at("settings"));
                const auto result = provider->open();
                if (result.isFailure() || result.isRedirecting() || !provider->isAvailable() || !provider->isReadable()) {
                    if (result.isFailure())
                        log::warn("Failed to open project provider {} (name: {}; type: {}): {}", id, provider->getName(), providerType.get(), result.getErrorMessage());
                    else
                        log::warn("Failed to open project provider {} (name: {}; type: {})", id, provider->getName(), providerType.get());
                    removeProviderForProjectLoad(provider.get());
                    continue;
                }
                EventProviderOpened::post(provider.get());
            } catch (const std::exception &error) {
                log::warn("Failed to load project provider {}: {}", id, error.what());
                if (auto *provider = getProviderById(id); provider != nullptr) {
                    removeProviderForProjectLoad(provider);
                }
            }
        }

        for (const auto id : projectState.projectProviderIds) {
            if (!projectState.closedProjectProviderIds.contains(id) && getProviderById(id) == nullptr)
                projectState.failedProviderIds.insert(id);
        }
        if (manifest->activeProviderId.has_value()) {
            if (auto *active = getProviderById(*manifest->activeProviderId); active != nullptr)
                ImHexApi::Provider::setCurrentProvider(active);
        }

        return true;
    }

    bool storeProviders(const std::fs::path &root, const std::fs::path &sourceRoot, ProviderSettings &storedSettings) {
        const auto basePath = std::fs::path(ProjectManager::ProjectDirectory) / "providers";
        auto &projectState = state();

        std::set<u32> excludedProviderIds;
        for (const auto id : projectState.projectProviderIds) {
            if (const auto *provider = getProviderById(id); provider != nullptr) {
                if (!canPersistProvider(provider))
                    excludedProviderIds.insert(id);
            } else if (const auto settings = projectState.projectProviderSettings.find(id);
                       settings != projectState.projectProviderSettings.end()) {
                try {
                    if (!canPersistProvider(nlohmann::json::parse(settings->second)))
                        excludedProviderIds.insert(id);
                } catch (const std::exception &) {
                }
            }
        }
        for (const auto id : excludedProviderIds) {
            projectState.projectProviderIds.erase(id);
            projectState.closedProjectProviderIds.erase(id);
            projectState.projectProviderSettings.erase(id);
            projectState.associations.erase(id);
            std::error_code error;
            std::fs::remove(root / basePath / fmt::format("{}.json", id), error);
        }

        auto providerSettings = projectState.projectProviderSettings;
        std::set<u32> serializedActiveProviderIds;
        for (const auto *provider : ImHexApi::Provider::getProviders()) {
            if (!canPersistProvider(provider) || !projectState.projectProviderIds.contains(provider->getID()))
                continue;
            if (isProviderReplacement(provider))
                continue;

            serializedActiveProviderIds.insert(provider->getID());
            providerSettings[provider->getID()] = nlohmann::json({
                { "type", provider->getTypeName() },
                { "settings", provider->storeSettings({}) }
            }).dump(4);
        }

        for (const auto id : projectState.projectProviderIds) {
            auto settings = providerSettings.find(id);
            if (settings == providerSettings.end())
                continue;

            if (!serializedActiveProviderIds.contains(id))
                settings->second = rebaseStoredProviderSettings(settings->second, sourceRoot, root);
            if (!writeProjectFile(root, basePath / fmt::format("{}.json", id), settings->second))
                return false;
        }

        if (!writeProjectFile(root, basePath / "providers.json",
            serializeProviderManifest(projectState.projectProviderIds, projectState.closedProjectProviderIds)))
            return false;

        storedSettings = std::move(providerSettings);
        return true;
    }

    void removeProviderFromProject(u32 id) {
        auto &projectState = state();
        auto *provider = getProviderById(id);
        projectState.projectProviderIds.erase(id);
        projectState.closedProjectProviderIds.erase(id);
        projectState.projectProviderSettings.erase(id);

        // Membership is not document ownership. Keep bindings and working
        // analysis intact while the source remains open in this session.
        if (provider == nullptr)
            projectState.associations.erase(id);

        scheduleProviderMetadataRemoval(id);
    }

    bool persistImportedProjectMetadata() {
        auto &projectState = state();
        if (projectState.loadingProject || projectState.storingProject || !ProjectManager::isFolderProject())
            return false;

        cancelScheduledProjectMetadataSave();
        std::scoped_lock storageLock(projectStorageMutex());
        ProviderSettings storedSettings;
        const auto root = ProjectManager::getProjectRoot();
        if (!storeProviders(root, root, storedSettings) || !storeAssociations(root))
            return false;

        projectState.projectProviderSettings = std::move(storedSettings);
        projectState.dirtyProviderSettings.clear();
        projectState.removedProviderSettings.clear();
        projectState.providerManifestDirty = false;
        projectState.associationsDirty = false;
        return true;
    }

    static bool scheduleProjectMetadataSave() {
        const auto &projectState = state();
        if (projectState.loadingProject || projectState.storingProject || !ProjectManager::isFolderProject())
            return false;

        s_projectSaveGeneration.fetch_add(1, std::memory_order_relaxed);
        s_projectSaveDeadline = ProjectSaveClock::now() + ProjectSaveDelay;
        return true;
    }

    void scheduleProviderMetadataSave(u32 id, bool manifestChanged) {
        auto &projectState = state();
        if (!projectState.projectProviderIds.contains(id) || !scheduleProjectMetadataSave())
            return;
        projectState.dirtyProviderSettings.insert(id);
        projectState.removedProviderSettings.erase(id);
        projectState.providerManifestDirty = projectState.providerManifestDirty || manifestChanged;
    }

    void scheduleProviderMetadataRemoval(u32 id) {
        if (!scheduleProjectMetadataSave())
            return;
        auto &projectState = state();
        projectState.dirtyProviderSettings.erase(id);
        projectState.removedProviderSettings.insert(id);
        projectState.providerManifestDirty = true;
        projectState.associationsDirty = true;
    }

    void scheduleAssociationSave() {
        if (!scheduleProjectMetadataSave())
            return;
        state().associationsDirty = true;
    }

    void processScheduledProjectMetadataSave() {
        if (s_projectSaveInProgress || !s_projectSaveDeadline.has_value() ||
            ProjectSaveClock::now() < *s_projectSaveDeadline)
            return;

        if (!materializeRegisteredData()) {
            state().metadataSaveError = ProjectManager::getProjectRoot().string();
            s_projectSaveDeadline = ProjectSaveClock::now() + ProjectSaveDelay;
            return;
        }
        const auto generation = s_projectSaveGeneration.load(std::memory_order_relaxed);
        auto snapshot = createProjectMetadataSnapshot();
        if (!snapshot.has_value()) {
            s_projectSaveDeadline = ProjectSaveClock::now() + ProjectSaveDelay;
            return;
        }

        s_projectSaveDeadline.reset();
        s_projectSaveInProgress = true;
        TaskManager::createBackgroundTask("Saving project metadata", [generation, snapshot = std::move(*snapshot)](Task &) mutable {
            bool success = false;
            {
                std::scoped_lock storageLock(projectStorageMutex());
                if (generation == s_projectSaveGeneration.load(std::memory_order_relaxed))
                    success = writeProjectMetadataSnapshot(snapshot);
            }

            TaskManager::doLater([generation, success, snapshot = std::move(snapshot)]() mutable {
                s_projectSaveInProgress = false;
                if (generation != s_projectSaveGeneration.load(std::memory_order_relaxed))
                    return;
                if (!success) {
                    log::error("Failed to autosave project metadata at {}", snapshot.root.string());
                    state().metadataSaveError = snapshot.root.string();
                    s_projectSaveDeadline = ProjectSaveClock::now() + ProjectSaveDelay;
                    return;
                }
                if (!ProjectManager::isFolderProject() ||
                    ProjectManager::getProjectRoot().lexically_normal() != snapshot.root.lexically_normal())
                    return;

                auto &projectState = state();
                projectState.metadataSaveError.clear();
                for (const auto id : snapshot.removedProviderIds) {
                    projectState.projectProviderIds.erase(id);
                    projectState.closedProjectProviderIds.erase(id);
                    projectState.associations.erase(id);
                }
                for (auto &[id, settings] : snapshot.providerSettings) {
                    projectState.projectProviderSettings[id] = std::move(settings);
                    projectState.dirtyProviderSettings.erase(id);
                    if (auto *provider = getProviderById(id); provider != nullptr)
                        provider->markMetadataDirty(false);
                }
                for (const auto id : snapshot.removedProviderIds) {
                    projectState.projectProviderSettings.erase(id);
                    projectState.removedProviderSettings.erase(id);
                }
                if (snapshot.providerManifest.has_value())
                    projectState.providerManifestDirty = false;
                if (snapshot.associations.has_value())
                    projectState.associationsDirty = false;
            });
        });
    }

    void cancelScheduledProjectMetadataSave() {
        s_projectSaveGeneration.fetch_add(1, std::memory_order_relaxed);
        s_projectSaveDeadline.reset();
    }

    std::mutex &projectStorageMutex() {
        return s_projectStorageMutex;
    }

    bool reopenProviderWithNewSettings(u32 id) {
        auto &projectState = state();
        if (!ProjectManager::isFolderProject() || !projectState.projectProviderIds.contains(id) ||
            getProviderById(id) != nullptr ||
            std::ranges::any_of(projectState.providerReplacements, [id](const auto &entry) { return entry.second == id; }) ||
            TaskManager::getRunningTaskCount() != 0)
            return false;

        const auto storedSettings = projectState.projectProviderSettings.find(id);
        if (storedSettings == projectState.projectProviderSettings.end())
            return false;

        try {
            const auto descriptor = nlohmann::json::parse(storedSettings->second);
            const auto providerType = UnlocalizedString(descriptor.at("type").get<std::string>());
            const auto candidate = ContentRegistry::Provider::impl::create(providerType);
            if (candidate != nullptr) {
                if (auto *picker = dynamic_cast<prv::IProviderFilePicker *>(candidate.get()); picker != nullptr) {
                    fs::openFileBrowser(fs::DialogMode::Open, picker->getValidExtensions(), [id, descriptor](const auto &path) mutable {
                        auto updated = descriptor;
                        updated["settings"]["path"] = wolv::io::fs::toNormalizedPathString(std::fs::absolute(path));
                        auto &settings = state().projectProviderSettings[id];
                        const auto original = settings;
                        settings = updated.dump(4);
                        if (const auto result = openStoredProjectProvider(id); result.isFailure()) {
                            settings = original;
                            state().failedProviderIds.insert(id);
                            ui::ToastError::open(std::string(result.getErrorMessage()));
                        } else {
                            scheduleProviderMetadataSave(id, true);
                        }
                    });
                    return true; // Cancelling a file chooser is not a repair failure.
                }
            }
            auto provider = ImHexApi::Provider::createProvider(providerType);
            if (provider == nullptr || !std::ranges::contains(ImHexApi::Provider::getProviders(), provider.get()))
                return false;

            projectState.providerReplacements[provider.get()] = id;
            return true;
        } catch (const std::exception &error) {
            log::warn("Failed to reconfigure project provider {}: {}", id, error.what());
            return false;
        }
    }

}

namespace hex::plugin::builtin::project {

    void rememberProviderTabOrder(const std::vector<u32> &ids) {
        auto &projectState = impl::state();
        if (projectState.loadingProject || ids == projectState.providerTabOrder || ids.empty())
            return;
        projectState.providerTabOrder = ids;
        projectState.providerManifestDirty = true;
        impl::scheduleAssociationSave();
    }

    bool createProjectFile() {
        const auto reportFailure = [] {
            ui::ToastError::open(fmt::format("hex.builtin.popup.error.project.entry.create_file"_lang, "Untitled.bin"));
            return false;
        };
        if (!ProjectManager::isFolderProject() && !ProjectManager::loadTemporaryProject())
            return reportFailure();

        const auto root = ProjectManager::getProjectRoot();
        return fs::openFileBrowser(fs::DialogMode::Save, {}, [reportFailure](const auto &path) {
            std::error_code error;
            if (std::fs::exists(path, error) || error) {
                ui::ToastError::open("hex.builtin.popup.error.project.new_file_exists"_lang);
                return;
            }
            wolv::io::File file(path, wolv::io::File::Mode::Create);
            const std::array<u8, 1> contents = { 0x00 };
            if (!file.isValid() || file.writeBuffer(contents.data(), contents.size()) != static_cast<i64>(contents.size()) || !file.flush()) {
                file.close();
                std::fs::remove(path, error);
                reportFailure();
                return;
            }
            file.close();

            auto provider = ImHexApi::Provider::createProvider("hex.builtin.provider.file"_unlocalized, true);
            auto *filePicker = dynamic_cast<prv::IProviderFilePicker *>(provider.get());
            if (filePicker == nullptr) {
                if (provider != nullptr)
                    ImHexApi::Provider::remove(provider.get(), true);
                std::fs::remove(path, error);
                reportFailure();
                return;
            }
            filePicker->setPickedPath(path);
            ImHexApi::Provider::openProvider(std::move(provider));
        }, (root / "Untitled.bin").string());
    }

    prv::Provider *openProviderForPath(const std::filesystem::path &path, const prv::Provider *excludedProvider) {
        for (auto *provider : ImHexApi::Provider::getProviders()) {
            if (provider == excludedProvider)
                continue;
            auto *filePicker = dynamic_cast<prv::IProviderFilePicker *>(provider);
            if (filePicker == nullptr)
                continue;

            if (impl::isSameFile(filePicker->getPickedPath(), path))
                return provider;
        }

        const auto providerId = impl::findClosedProviderForPath(path);
        if (!providerId.has_value())
            return nullptr;

        auto result = impl::openStoredProjectProvider(*providerId);
        if (result.isFailure()) {
            ui::ToastError::open(fmt::format("hex.builtin.provider.error.open"_lang, result.getErrorMessage()));
            return nullptr;
        }

        return impl::getProviderById(*providerId);
    }

}
