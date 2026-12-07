#include <content/project/internal.hpp>

#include <algorithm>

#include <hex/api/content_registry/provider.hpp>
#include <hex/api/project_manager.hpp>
#include <hex/api/task_manager.hpp>
#include <hex/providers/file_backed_provider_data.hpp>
#include <toasts/toast_notification.hpp>
#include <content/project.hpp>
#include <hex/helpers/fs.hpp>
#include <hex/helpers/logger.hpp>
#include <hex/providers/provider.hpp>

#include <wolv/io/file.hpp>

#include <nlohmann/json.hpp>

#if defined(OS_WINDOWS)
    #include <windows.h>
#endif

namespace hex::plugin::builtin::project::impl {

    namespace {

        std::optional<std::fs::path> parseAssociation(const nlohmann::json &value) {
            if (value.is_string()) {
                auto path = std::fs::path(value.get<std::string>());
                if (!path.empty() && !path.is_absolute() &&
                    std::ranges::none_of(path, [](const auto &part) { return part == ".."; }) &&
                    !path.generic_string().starts_with(".imhex/"))
                    return path;
            } else if (value.is_object() && value.size() == 2 && value.value("kind", "") == "link" &&
                       value.contains("path") && value["path"].is_string()) {
                auto path = std::fs::path(value["path"].get<std::string>());
                if (!path.empty() && path.is_absolute())
                    return path.lexically_normal();
            }
            return std::nullopt;
        }

    }

    bool isSafeProjectPath(const std::fs::path &path) {
        if (path.empty() || path.is_absolute())
            return false;

        if (std::ranges::any_of(path, [](const auto &part) { return part == ".."; }))
            return false;

        std::error_code error;
        const auto root = std::fs::weakly_canonical(ProjectManager::getProjectRoot(), error);
        const auto resolvedPath = std::fs::weakly_canonical(root / path, error);
        if (error)
            return false;

        const auto relativePath = resolvedPath.lexically_relative(root);
        return !relativePath.empty() && !relativePath.is_absolute() &&
               std::ranges::none_of(relativePath, [](const auto &part) { return part == ".."; });
    }

    bool validateProjectSettings(const std::fs::path &root) {
        try {
            const auto settings = nlohmann::json::parse(readProjectFile(root, projectSettingsPath()));
            const auto version = settings.at("version").get<u32>();
            if (version != ProjectFormatVersion)
                throw std::runtime_error("Unsupported project format version " + std::to_string(version));

            const auto &associations = settings.at("associations");
            if (!associations.is_object())
                return false;

            for (const auto &[providerId, entries] : associations.items()) {
                std::ignore = std::stoul(providerId);
                if (!entries.is_object())
                    return false;
                for (const auto &[typeId, pathValue] : entries.items()) {
                    std::ignore = typeId;
                    if (!parseAssociation(pathValue).has_value())
                        return false;
                }
            }
            return true;
        } catch (const std::exception &error) {
            log::error("Failed to validate project settings at {}: {}", root.string(), error.what());
            return false;
        }
    }

    std::string readProjectFile(const std::fs::path &root, const std::fs::path &path) {
        return wolv::io::File(root / path, wolv::io::File::Mode::Read).readString();
    }

    bool writeProjectFile(const std::fs::path &root, const std::fs::path &path, const std::string &content) {
        const auto outputPath = root / path;
        auto temporaryPath = outputPath;
        temporaryPath += ".tmp";

        std::error_code error;
        std::fs::create_directories(outputPath.parent_path(), error);
        if (error)
            return false;

        std::fs::remove(temporaryPath, error);
        error.clear();
        wolv::io::File file(temporaryPath, wolv::io::File::Mode::Create);
        if (!file.isValid() || file.writeString(content) != static_cast<i64>(content.size()) || !file.flush()) {
            file.close();
            std::fs::remove(temporaryPath, error);
            return false;
        }
        file.close();

        #if defined(OS_WINDOWS)
            if (!MoveFileExW(temporaryPath.c_str(), outputPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                std::fs::remove(temporaryPath, error);
                return false;
            }
        #else
            std::fs::rename(temporaryPath, outputPath, error);
            if (error) {
                std::fs::remove(temporaryPath, error);
                return false;
            }
        #endif

        return true;
    }

    void loadAssociations(const std::fs::path &root) {
        auto &associations = state().associations;
        associations.clear();
        if (!std::fs::is_regular_file(root / projectSettingsPath()))
            return;

        try {
            const auto settings = nlohmann::json::parse(readProjectFile(root, projectSettingsPath()));
            const auto &association = settings.at("associations");
            for (const auto &[providerId, entries] : association.items()) {
                const auto id = std::stoul(providerId);
                if (!state().projectProviderIds.contains(id))
                    continue;
                for (const auto &[handler, pathValue] : entries.items()) {
                    auto path = parseAssociation(pathValue);
                    if (path.has_value() && (path->is_absolute() || isSafeProjectPath(*path)))
                        associations[id][handler] = std::move(*path);
                }
            }
        } catch (const std::exception &error) {
            associations.clear();
            log::warn("Failed to load project associations: {}", error.what());
        }
    }

    std::string serializeAssociations(const std::set<u32> &providerIds) {
        nlohmann::json associations = nlohmann::json::object();
        for (const auto &[providerId, entries] : state().associations) {
            if (!providerIds.contains(providerId))
                continue;
            for (const auto &[handler, path] : entries) {
                if (path.is_absolute()) {
                    associations[std::to_string(providerId)][handler] = {
                        { "kind", "link" },
                        { "path", path.generic_string() }
                    };
                } else {
                    associations[std::to_string(providerId)][handler] = path.generic_string();
                }
            }
        }

        return nlohmann::json({
            { "version", ProjectFormatVersion },
            { "associations", std::move(associations) }
        }).dump(4);
    }

    bool storeAssociations(const std::fs::path &root) {
        return writeProjectFile(root, projectSettingsPath(), serializeAssociations(state().projectProviderIds));
    }

    std::string rebaseStoredProviderSettings(const std::string &serializedSettings,
                                              const std::fs::path &sourceRoot,
                                              const std::fs::path &destinationRoot) {
        if (sourceRoot.empty() || sourceRoot.lexically_normal() == destinationRoot.lexically_normal())
            return serializedSettings;

        try {
            auto descriptor = nlohmann::json::parse(serializedSettings);
            const auto providerType = UnlocalizedString(descriptor.at("type").get<std::string>());
            const auto provider = ContentRegistry::Provider::impl::create(providerType);
            if (provider == nullptr || dynamic_cast<prv::IProviderFilePicker *>(provider.get()) == nullptr)
                return serializedSettings;

            auto &settings = descriptor.at("settings");
            if (!settings.contains("path") || !settings["path"].is_string())
                return serializedSettings;

            auto path = std::fs::path(settings["path"].get<std::string>());
            const bool storesAbsolutePath = path.is_absolute();

            std::error_code error;
            const auto sourcePath = std::fs::weakly_canonical(path.is_absolute() ? path : sourceRoot / path, error);
            const auto canonicalSourceRoot = std::fs::weakly_canonical(sourceRoot, error);
            if (!error) {
                const auto relativePath = sourcePath.lexically_relative(canonicalSourceRoot);
                if (!relativePath.empty() && !relativePath.is_absolute() &&
                    std::ranges::none_of(relativePath, [](const auto &part) { return part == ".."; }) &&
                    std::fs::exists(destinationRoot / relativePath, error) && !error) {
                    settings["path"] = wolv::io::fs::toNormalizedPathString(
                        storesAbsolutePath ? destinationRoot / relativePath : relativePath);
                    return descriptor.dump(4);
                }
            }

            if (path.is_absolute())
                return serializedSettings;

            error.clear();
            const auto rebasedPath = std::fs::proximate(sourceRoot / path, destinationRoot, error);
            if (error)
                return serializedSettings;

            settings["path"] = wolv::io::fs::toNormalizedPathString(rebasedPath);
            return descriptor.dump(4);
        } catch (const std::exception &error) {
            log::warn("Failed to rebase stored project provider settings: {}", error.what());
            return serializedSettings;
        }
    }

    bool copyTemporaryProjectFiles(const std::fs::path &source, const std::fs::path &destination,
                                   std::vector<std::fs::path> &copiedEntries) {
        std::error_code error;
        const auto canonicalSource = std::fs::weakly_canonical(source, error);
        if (error)
            return false;

        std::fs::create_directories(destination, error);
        if (error)
            return false;

        const auto canonicalDestination = std::fs::weakly_canonical(destination, error);
        if (error)
            return false;

        const auto destinationInSource = canonicalDestination.lexically_relative(canonicalSource);
        const auto sourceInDestination = canonicalSource.lexically_relative(canonicalDestination);
        const auto isDescendant = [](const std::fs::path &relative) {
            return !relative.empty() && !relative.is_absolute() &&
                std::ranges::none_of(relative, [](const auto &part) { return part == ".."; });
        };
        if (canonicalSource == canonicalDestination || isDescendant(destinationInSource) || isDescendant(sourceInDestination))
            return false;

        if (std::fs::exists(canonicalDestination / ProjectManager::ProjectDirectory, error) || error)
            return false;

        std::vector<std::fs::path> sourceEntries;
        for (const auto &entry : std::fs::directory_iterator(canonicalSource, error)) {
            if (error)
                return false;
            if (entry.path().filename() == ProjectManager::ProjectDirectory)
                continue;

            const auto destinationPath = canonicalDestination / entry.path().filename();
            if (std::fs::exists(destinationPath, error) || error)
                return false;
            sourceEntries.push_back(entry.path());
        }

        for (const auto &entry : sourceEntries) {
            const auto destinationPath = canonicalDestination / entry.filename();
            std::fs::copy(entry, destinationPath, std::fs::copy_options::recursive, error);
            if (error) {
                std::fs::remove_all(destinationPath, error);
                for (const auto &copiedEntry : copiedEntries)
                    std::fs::remove_all(copiedEntry, error);
                copiedEntries.clear();
                return false;
            }
            copiedEntries.push_back(destinationPath);
        }

        return true;
    }

    bool isPathInProject(const std::fs::path &path, const std::fs::path &root, std::fs::path &relativePath) {
        std::error_code error;
        const auto canonicalPath = std::fs::weakly_canonical(path, error);
        const auto canonicalRoot = std::fs::weakly_canonical(root, error);
        if (error)
            return false;

        relativePath = canonicalPath.lexically_relative(canonicalRoot);
        return !relativePath.empty() && !relativePath.is_absolute() &&
            std::ranges::none_of(relativePath, [](const auto &part) { return part == ".."; });
    }

}

namespace hex::plugin::builtin::project {

    std::string exportProject(const std::filesystem::path &destination, bool background) {
        using namespace impl;
        if (!ProjectManager::isFolderProject())
            return "hex.builtin.popup.error.project.export.no_project"_lang;
        if (ImHexApi::Provider::isDataDirty())
            return "hex.builtin.popup.error.project.export.unsaved"_lang;

        try {
            const auto root = std::filesystem::weakly_canonical(ProjectManager::getProjectRoot());
            const auto target = std::filesystem::weakly_canonical(destination);
            const auto isInside = [](const auto &path, const auto &base) {
                const auto relative = path.lexically_relative(base);
                return !relative.empty() && !relative.is_absolute() &&
                    std::ranges::none_of(relative, [](const auto &part) { return part == ".."; });
            };
            if (isInside(target, root) || isInside(root, target) ||
                (std::filesystem::exists(target) && !std::filesystem::is_empty(target)))
                return "hex.builtin.popup.error.project.export.empty_folder"_lang;
            if (!ProjectManager::store())
                return "hex.builtin.popup.error.project.save"_lang;

            // Capture metadata on the UI thread. The potentially large file
            // copies below need no access to providers or mutable project state.
            std::map<std::filesystem::path, std::filesystem::path> dependencies;
            std::set<std::filesystem::path> reserved;
            const auto collect = [&](const std::filesystem::path &input, const std::filesystem::path &directory) {
                const auto absolute = std::filesystem::weakly_canonical(input.is_absolute() ? input : root / input);
                if (!std::filesystem::is_regular_file(absolute))
                    throw std::runtime_error(fmt::format("hex.builtin.popup.error.project.export.missing"_lang, absolute.string()));
                if (isInside(absolute, root))
                    return absolute.lexically_relative(root);
                if (const auto entry = dependencies.find(absolute); entry != dependencies.end())
                    return entry->second;
                auto path = directory / absolute.filename();
                for (u32 suffix = 1; reserved.contains(path) || std::filesystem::exists(root / path); ++suffix)
                    path = directory / fmt::format("{}-{}{}", absolute.stem().string(), suffix, absolute.extension().string());
                reserved.insert(path);
                dependencies[absolute] = path;
                return path;
            };

            std::map<std::filesystem::path, std::string> metadata;
            const auto providerDirectory = std::filesystem::path(ProjectManager::ProjectDirectory) / "providers";
            metadata[providerDirectory / "providers.json"] =
                serializeProviderManifest(state().projectProviderIds, state().closedProjectProviderIds);
            for (const auto id : state().projectProviderIds) {
                const auto settings = state().projectProviderSettings.find(id);
                if (settings == state().projectProviderSettings.end())
                    throw std::runtime_error("Missing data source settings");
                auto descriptor = nlohmann::json::parse(settings->second);
                const auto type = UnlocalizedString(descriptor.at("type").get<std::string>());
                const auto provider = ContentRegistry::Provider::impl::create(type);
                if (provider == nullptr)
                    throw std::runtime_error(fmt::format("hex.builtin.popup.error.project.export.unsupported"_lang, type.get()));
                if (dynamic_cast<prv::IProviderFilePicker *>(provider.get()) != nullptr) {
                    descriptor["settings"]["path"] = collect(
                        std::filesystem::path(descriptor["settings"].at("path").get<std::string>()), "sources").generic_string();
                } else if (type.get() != "hex.builtin.provider.view") {
                    throw std::runtime_error(fmt::format("hex.builtin.popup.error.project.export.unsupported"_lang, type.get()));
                }
                metadata[providerDirectory / fmt::format("{}.json", id)] = descriptor.dump(4);
            }
            auto associations = nlohmann::json::parse(serializeAssociations(state().projectProviderIds));
            for (auto &[id, entries] : associations["associations"].items()) {
                std::ignore = id;
                for (auto &[type, value] : entries.items()) {
                    std::ignore = type;
                    const auto path = value.is_string() ? value.get<std::string>() : value.at("path").get<std::string>();
                    value = collect(std::filesystem::path(path), "analysis").generic_string();
                }
            }
            metadata[projectSettingsPath()] = associations.dump(4);

            const auto copy = [root, target, dependencies = std::move(dependencies), metadata = std::move(metadata)]() -> std::string {
                std::vector<std::filesystem::path> created;
                const auto cleanup = [&] {
                    for (auto it = created.rbegin(); it != created.rend(); ++it) {
                        std::error_code error;
                        std::filesystem::remove_all(*it, error);
                    }
                };
                try {
                    // Recheck before touching a destination that may have changed
                    // while an asynchronous export was waiting to run.
                    if (std::filesystem::exists(target) && !std::filesystem::is_empty(target))
                        return "hex.builtin.popup.error.project.export.empty_folder"_lang;
                    std::filesystem::create_directories(target);
                    for (std::filesystem::recursive_directory_iterator it(root), end; it != end; ++it) {
                        const auto relative = it->path().lexically_relative(root);
                        if (relative == std::filesystem::path(ProjectManager::ProjectDirectory) / "trash") {
                            it.disable_recursion_pending();
                            continue;
                        }
                        if (it->is_symlink())
                            throw std::runtime_error(fmt::format("hex.builtin.popup.error.project.export.symlink"_lang, it->path().string()));
                        if (it->is_directory()) {
                            if (std::filesystem::create_directory(target / relative))
                                created.push_back(target / relative);
                        } else if (it->is_regular_file()) {
                            created.push_back(target / relative);
                            std::filesystem::copy_file(it->path(), target / relative);
                        }
                    }
                    for (const auto &[source, relative] : dependencies) {
                        if (std::filesystem::create_directories((target / relative).parent_path()))
                            created.push_back((target / relative).parent_path());
                        created.push_back(target / relative);
                        std::filesystem::copy_file(source, target / relative);
                    }
                    for (const auto &[relative, contents] : metadata) {
                        if (!writeProjectFile(target, relative, contents))
                            throw std::runtime_error(fmt::format("hex.builtin.popup.error.project.save_path"_lang, (target / relative).string()));
                    }
                    return {};
                } catch (const std::exception &error) {
                    cleanup();
                    return error.what();
                }
            };
            if (!background)
                return copy();
            TaskManager::createTask("hex.builtin.task.project.export"_unlocalized, ProgressValue::None(), [copy](Task &) {
                const auto error = copy();
                TaskManager::doLater([error] {
                    if (!error.empty())
                        ui::ToastError::open(error);
                    else
                        ui::ToastInfo::open("hex.builtin.popup.project.export.success"_lang);
                });
            });
            return {};
        } catch (const std::exception &error) {
            return error.what();
        }
    }

}
