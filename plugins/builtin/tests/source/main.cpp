#include <iostream>
#include <hex/test/tests.hpp>
#include <hex/api/plugin_manager.hpp>
#include <content/views/view_patches.hpp>
#include <hex/api/task_manager.hpp>
#include <hex/api/events/events_provider.hpp>
#include <hex/api/events/requests_interaction.hpp>
#include <hex/api/imhex_api/bookmarks.hpp>
#include <hex/api/imhex_api/provider.hpp>
#include <hex/api/imhex_api/system.hpp>
#include <hex/api/content_registry/pattern_language.hpp>
#include <hex/api/project_manager.hpp>
#include <hex/helpers/tar.hpp>
#include <hex/providers/file_backed_provider_data.hpp>
#include <content/legacy_project_importer.hpp>
#include <content/project.hpp>
#include <content/global_actions.hpp>
#include <content/project/internal.hpp>
#include <content/recent.hpp>
#include <content/helpers/encoding_chooser.hpp>

#include <pl/pattern_language.hpp>
#include <nlohmann/json.hpp>
#include <wolv/io/file.hpp>

using namespace hex;
using namespace hex::plugin::builtin;

namespace {

    std::shared_ptr<prv::Provider> openProjectTestFile(const std::filesystem::path &path) {
        auto provider = ImHexApi::Provider::createProvider("hex.builtin.provider.file"_unlocalized, true);
        auto *picker = dynamic_cast<prv::IProviderFilePicker *>(provider.get());
        if (picker == nullptr)
            return nullptr;
        picker->setPickedPath(path);
        if (provider->open().isFailure())
            return nullptr;
        EventProviderOpened::post(provider.get());
        return provider;
    }

}

TEST_SEQUENCE("Project/FolderSemantics") {
    INIT_PLUGIN("Built-in");
    const auto root = std::filesystem::current_path() / "project_folder_semantics";
    const auto external = std::filesystem::current_path() / "project_folder_semantics.bin";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    wolv::io::File(root / "existing.txt", wolv::io::File::Mode::Create).writeString("untouched");
    wolv::io::File(external, wolv::io::File::Mode::Create).writeVector({ 0x12 });

    const auto originalPath = ProjectManager::getPath();
    TEST_ASSERT(!ProjectManager::load(root));
    TEST_ASSERT(!std::filesystem::exists(root / ".imhex"));
    TEST_ASSERT(ProjectManager::getPath() == originalPath);
    TEST_ASSERT(project::createEmptyProject(root).empty());
    TEST_ASSERT(!ProjectManager::isTemporaryProject());
    TEST_ASSERT(wolv::io::File(root / "existing.txt", wolv::io::File::Mode::Read).readString() == "untouched");

    auto provider = openProjectTestFile(external);
    TEST_ASSERT(provider != nullptr);
    const auto id = provider->getID();
    RequestSetPatternLanguageCode::post("u8 original @ 0;");
    TEST_ASSERT(ProjectManager::store());
    const auto binding = FileBackedProviderDataRegistry::getBinding(provider.get(), "hex.builtin.pattern-source");
    TEST_ASSERT(binding.has_value());
    TEST_ASSERT(binding->parent_path() == root / "analysis");
    TEST_ASSERT(project::impl::state().projectProviderIds.contains(id));

    project::impl::removeProviderFromProject(id);
    TEST_ASSERT(!project::impl::state().projectProviderIds.contains(id));
    TEST_ASSERT(FileBackedProviderDataRegistry::getBinding(provider.get(), "hex.builtin.pattern-source") == binding);
    TEST_ASSERT(wolv::io::File(*binding, wolv::io::File::Mode::Read).readString() == "u8 original @ 0;");
    project::impl::state().projectProviderIds.insert(id);
    TEST_ASSERT(ProjectManager::store());

    const u8 changed = 0x34;
    provider->write(0, &changed, 1);
    TEST_ASSERT(provider->isDataDirty());
    bool switched = false;
    confirmProjectTransition([&] { switched = true; });
    TEST_ASSERT(!switched);
    TEST_ASSERT(provider->isDataDirty());
    provider->markDataDirty(false);

    auto second = openProjectTestFile(root / "existing.txt");
    TEST_ASSERT(second != nullptr);
    const auto secondId = second->getID();
    project::rememberProviderTabOrder({ secondId, id });
    ImHexApi::Provider::setCurrentProvider(provider.get());
    TEST_ASSERT(ProjectManager::store());
    provider.reset();
    second.reset();
    TEST_ASSERT(ProjectManager::load(root));
    const auto restored = ImHexApi::Provider::getProviders();
    TEST_ASSERT(restored.size() == 2);
    TEST_ASSERT(restored[0]->getID() == secondId);
    TEST_ASSERT(restored[1]->getID() == id);
    TEST_ASSERT(ImHexApi::Provider::get()->getID() == id);
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/FileOperations") {
    INIT_PLUGIN("Built-in");
    const auto root = std::filesystem::current_path() / "project_file_operations";
    std::filesystem::remove_all(root);
    TEST_ASSERT(project::createEmptyProject(root).empty());
    std::filesystem::create_directory(root / "original");
    wolv::io::File(root / "original/data.bin", wolv::io::File::Mode::Create).writeVector({ 0xAB });
    auto provider = openProjectTestFile(root / "original/data.bin");
    TEST_ASSERT(provider != nullptr);
    const auto pattern = root / "original/pattern.hexpat";
    wolv::io::File(pattern, wolv::io::File::Mode::Create).writeString("u8 item @ 0;");
    TEST_ASSERT(FileBackedProviderDataRegistry::bind(provider.get(), "hex.builtin.pattern-source", pattern));
    TEST_ASSERT(ProjectManager::store());

    TEST_ASSERT(project::moveProjectEntry("original", "renamed"));
    auto *picker = dynamic_cast<prv::IProviderFilePicker *>(provider.get());
    TEST_ASSERT(picker->getPickedPath() == root / "renamed/data.bin");
    TEST_ASSERT(FileBackedProviderDataRegistry::getBinding(provider.get(), "hex.builtin.pattern-source") == root / "renamed/pattern.hexpat");
    TEST_ASSERT(!project::trashProjectEntry("renamed")); // Open binary sources are protected.
    TEST_ASSERT(project::trashProjectEntry("renamed/pattern.hexpat"));
    TEST_ASSERT(!std::filesystem::exists(root / "renamed/pattern.hexpat"));
    TEST_ASSERT(!FileBackedProviderDataRegistry::isBound(provider.get(), "hex.builtin.pattern-source"));
    TEST_ASSERT(project::restoreLastDeletedEntry());
    TEST_ASSERT(wolv::io::File(root / "renamed/pattern.hexpat", wolv::io::File::Mode::Read).readString() == "u8 item @ 0;");
    TEST_ASSERT(FileBackedProviderDataRegistry::isBound(provider.get(), "hex.builtin.pattern-source"));
    TEST_ASSERT(!project::trashProjectEntry("../outside"));
    TEST_ASSERT(!project::trashProjectEntry(".imhex"));
    TEST_ASSERT(!project::restoreLastDeletedEntry());
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/PortableExport") {
    INIT_PLUGIN("Built-in");
    const auto root = std::filesystem::current_path() / "project_portable_export";
    const auto external = std::filesystem::current_path() / "project_portable_export_external";
    const auto destination = std::filesystem::current_path() / "project_portable_export_copy";
    std::filesystem::remove_all(root);
    std::filesystem::remove_all(external);
    std::filesystem::remove_all(destination);
    std::filesystem::create_directories(external);
    TEST_ASSERT(project::createEmptyProject(root).empty());
    wolv::io::File(external / "data.bin", wolv::io::File::Mode::Create).writeVector({ 0xCA, 0xFE });
    wolv::io::File(external / "pattern.hexpat", wolv::io::File::Mode::Create).writeString("u16 item @ 0;");
    auto provider = openProjectTestFile(external / "data.bin");
    TEST_ASSERT(provider != nullptr);
    const auto id = provider->getID();
    TEST_ASSERT(FileBackedProviderDataRegistry::bind(provider.get(), "hex.builtin.pattern-source", external / "pattern.hexpat"));
    TEST_ASSERT(ProjectManager::store());
    TEST_ASSERT(project::exportProject(destination).empty());
    TEST_ASSERT(ProjectManager::getPath() == root);
    TEST_ASSERT(wolv::io::File(destination / "sources/data.bin", wolv::io::File::Mode::Read).readVector() == std::vector<u8>({ 0xCA, 0xFE }));
    TEST_ASSERT(wolv::io::File(destination / "analysis/pattern.hexpat", wolv::io::File::Mode::Read).readString() == "u16 item @ 0;");
    const auto settings = nlohmann::json::parse(wolv::io::File(destination / ".imhex/project.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(settings["associations"][std::to_string(id)]["hex.builtin.pattern-source"] == "analysis/pattern.hexpat");
    TEST_ASSERT(!project::exportProject(destination).empty());
    TEST_ASSERT(!project::exportProject(root / "nested").empty());
    TEST_ASSERT(!std::filesystem::exists(root / "nested"));

    provider.reset();
    TEST_ASSERT(ProjectManager::load(destination));
    TEST_ASSERT(ImHexApi::Provider::get()->getID() == id);
    const auto binding = FileBackedProviderDataRegistry::getBinding(ImHexApi::Provider::get(), "hex.builtin.pattern-source");
    TEST_ASSERT(binding == destination / "analysis/pattern.hexpat");
    const auto *picker = dynamic_cast<prv::IProviderFilePicker *>(ImHexApi::Provider::get());
    TEST_ASSERT(picker->getPickedPath() == destination / "sources/data.bin");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/TemporaryPromotion") {
    INIT_PLUGIN("Built-in");
    // Only exercise a scratch session when the test runner has isolated config.
    const auto temporary = ProjectManager::getTemporaryProjectPath();
    const auto relative = temporary.lexically_relative(std::filesystem::current_path() / "test-config");
    TEST_ASSERT(!relative.empty() && !relative.is_absolute());
    TEST_ASSERT(std::ranges::none_of(relative, [](const auto &part) { return part == ".."; }));
    std::filesystem::remove_all(temporary);
    TEST_ASSERT(ProjectManager::loadTemporaryProject());
    const auto destination = std::filesystem::current_path() / "project_promoted_copy";
    const auto existing = std::filesystem::current_path() / "project_promotion_existing";
    std::filesystem::remove_all(destination);
    std::filesystem::remove_all(existing);
    std::filesystem::create_directories(existing / ".imhex");
    wolv::io::File(existing / ".imhex/sentinel", wolv::io::File::Mode::Create).writeString("untouched");
    wolv::io::File(temporary / "new.bin", wolv::io::File::Mode::Create).writeVector({ 0x12 });
    auto provider = openProjectTestFile(temporary / "new.bin");
    TEST_ASSERT(provider != nullptr);
    RequestSetPatternLanguageCode::post("u8 promoted @ 0;");
    const auto id = provider->getID();
    TEST_ASSERT(!ProjectManager::store(existing));
    TEST_ASSERT(ProjectManager::isTemporaryProject());
    TEST_ASSERT(wolv::io::File(existing / ".imhex/sentinel", wolv::io::File::Mode::Read).readString() == "untouched");
    const u8 pendingByte = 0x34;
    provider->write(0, &pendingByte, 1);
    TEST_ASSERT(provider->isDataDirty());
    TEST_ASSERT(ProjectManager::store(destination));
    TEST_ASSERT(!ProjectManager::isTemporaryProject());
    TEST_ASSERT(ProjectManager::getPath() == destination);
    const auto binding = FileBackedProviderDataRegistry::getBinding(provider.get(), "hex.builtin.pattern-source");
    TEST_ASSERT(binding.has_value());
    TEST_ASSERT(binding->parent_path() == destination / "analysis");
    TEST_ASSERT(wolv::io::File(*binding, wolv::io::File::Mode::Read).readString() == "u8 promoted @ 0;");
    TEST_ASSERT(provider->isDataDirty());
    TEST_ASSERT(wolv::io::File(destination / "new.bin", wolv::io::File::Mode::Read).readVector() == std::vector<u8>({ 0x12 }));
    u8 currentByte = 0;
    provider->read(0, &currentByte, 1);
    TEST_ASSERT(currentByte == pendingByte);
    provider->markDataDirty(false);
    TEST_ASSERT(!std::filesystem::exists(temporary));
    provider.reset();
    TEST_ASSERT(ProjectManager::load(destination));
    TEST_ASSERT(ImHexApi::Provider::get()->getID() == id);
    TEST_ASSERT(FileBackedProviderDataRegistry::getBinding(ImHexApi::Provider::get(), "hex.builtin.pattern-source") == binding);
    TEST_SUCCESS();
};

TEST_SEQUENCE("Encoding/ChooserLabels") {
    // The description reads first. The name goes below it, with the file after it when they differ.
    const auto described = getEncodingChoiceLines({ "ASCII", "American Standard Code for Information Interchange", { } }, "ascii");
    TEST_ASSERT(described.title == "American Standard Code for Information Interchange");
    TEST_ASSERT(described.subtitle == "ASCII");

    const auto renamed = getEncodingChoiceLines({ "KOI8-R", "Russian Cyrillic", { } }, "cyrillic_koi8_r");
    TEST_ASSERT(renamed.title == "Russian Cyrillic");
    TEST_ASSERT(renamed.subtitle == "KOI8-R (cyrillic_koi8_r)");

    // With no description the name reads first, so the first line is never empty.
    const auto plain = getEncodingChoiceLines({ "Thai", "", { } }, "thai");
    TEST_ASSERT(plain.title == "Thai");
    TEST_ASSERT(plain.subtitle.empty());

    const auto noDescription = getEncodingChoiceLines({ "KOI8-R", "", { } }, "cyrillic_koi8_r");
    TEST_ASSERT(noDescription.title == "KOI8-R");
    TEST_ASSERT(noDescription.subtitle == "cyrillic_koi8_r");

    // A table with no name of its own falls back to its file's name.
    const auto unnamed = getEncodingChoiceLines({ "", "", { } }, "thai");
    TEST_ASSERT(unnamed.title == "thai");
    TEST_ASSERT(unnamed.subtitle.empty());

    // A table answers to the name of every link that points at it, after its file's name.
    const auto linked = getEncodingChoiceLines({ "KOI8-R", "Russian Cyrillic", { "koi8-r", "cp878" } }, "cyrillic_koi8_r");
    TEST_ASSERT(linked.title == "Russian Cyrillic");
    TEST_ASSERT(linked.subtitle == "KOI8-R (cyrillic_koi8_r, koi8-r, cp878)");

    // With nothing else to say, the links alone fill the parentheses.
    const auto onlyLinks = getEncodingChoiceLines({ "Macintosh", "Mac OS Roman", { "mac" } }, "macintosh");
    TEST_ASSERT(onlyLinks.subtitle == "Macintosh (mac)");

    // The file's name drops only its extension.
    TEST_ASSERT(getEncodingFileName("cyrillic_koi8_r.tbl") == "cyrillic_koi8_r");

    TEST_SUCCESS();
};

TEST_SEQUENCE("Providers/ReadWrite") {
    INIT_PLUGIN("Built-in");

    const auto providerPath = std::filesystem::current_path() / "provider_read_write.bin";
    std::filesystem::remove(providerPath);
    wolv::io::File(providerPath, wolv::io::File::Mode::Create);

    auto providerPtr = openProjectTestFile(providerPath);
    TEST_ASSERT(providerPtr != nullptr);
    auto &provider = *providerPtr;

    TEST_ASSERT(provider.getSize() == 0);
    TEST_ASSERT(!provider.isDataDirty());
    TEST_ASSERT(!provider.isMetadataDirty());

    provider.resize(50);
    TEST_ASSERT(provider.getSize() == 50);
    TEST_ASSERT(provider.isDataDirty());
    TEST_ASSERT(!provider.isMetadataDirty());

    char buf[] = "\x99\x99"; // temporary value that should be overwritten
    provider.read(0, buf, 2);
    TEST_ASSERT(std::equal(buf, buf+2, "\x00\x00"));

    provider.write(0, "\xFF\xFF", 2);
    char buf2[] = "\x99\x99"; // temporary value that should be overwritten
    provider.read(0, buf2, 2);
    TEST_ASSERT(std::equal(buf2, buf2+2, "\xFF\xFF"));

    TEST_SUCCESS();
};

TEST_SEQUENCE("Providers/InvalidResize") {
    INIT_PLUGIN("Built-in");

    auto &pr = *ImHexApi::Provider::createProvider("hex.builtin.provider.file"_unlocalized, true);

    
    TEST_ASSERT(!pr.resize(-1));
    TEST_SUCCESS();
};

TEST_SEQUENCE("Providers/UndoRedoInsertBaseAddress") {
    INIT_PLUGIN("Built-in");

    const auto providerPath = std::filesystem::current_path() / "provider_undo_redo_base_address.bin";
    std::filesystem::remove(providerPath);
    wolv::io::File(providerPath, wolv::io::File::Mode::Create);

    auto providerPtr = openProjectTestFile(providerPath);
    TEST_ASSERT(providerPtr != nullptr);
    auto &provider = *providerPtr;
    provider.setBaseAddress(0x07);
    provider.insert(0x07, 1);

    std::vector<u64> observedSizes = { provider.getActualSize() };
    for (u32 cycle = 0; cycle < 8; cycle += 1) {
        provider.undo();
        observedSizes.push_back(provider.getActualSize());
        provider.redo();
        observedSizes.push_back(provider.getActualSize());
    }

    const std::vector<u64> expectedSizes = {
        1,
        0, 1,
        0, 1,
        0, 1,
        0, 1,
        0, 1,
        0, 1,
        0, 1,
        0, 1,
    };

    TEST_ASSERT(observedSizes == expectedSizes,
        "expected sizes [{}], observed sizes [{}]",
        fmt::join(expectedSizes, ", "), fmt::join(observedSizes, ", "));
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/ParseLegacy") {
    const auto projectPath = std::filesystem::current_path() / "legacy_project_test.hexproj";
    std::filesystem::remove(projectPath);

    const auto descriptor = nlohmann::json({
        { "type", "hex.builtin.provider.file" },
        { "settings", {
            { "baseAddress", 0 },
            { "currPage", 0 },
            { "path", "data.bin" }
        } }
    });
    {
        Tar tar(projectPath, Tar::Mode::Create);
        TEST_ASSERT(tar.isValid());
        tar.writeString("IMHEX_METADATA", "HEX\n1.39.0");
        nlohmann::json manifest;
        manifest["providers"] = std::vector<u32> { 7 };
        tar.writeString("providers/providers.json", manifest.dump());
        tar.writeString("providers/7.json", descriptor.dump());
        tar.writeString("7/bookmarks.json", R"({"bookmarks":[]})");
        tar.writeString("7/custom_encoding.tbl", "41=A");
        tar.writeString("7/patches.json", R"({"patches":{"16":255}})");
    }

    const auto parsed = parseLegacyProject(projectPath);
    TEST_ASSERT(isLegacyProjectFile(projectPath));
    TEST_ASSERT(parsed.isValid(), "{}", parsed.error);
    TEST_ASSERT(parsed.providers.size() == 1);
    TEST_ASSERT(parsed.providers.front().id == 7);
    TEST_ASSERT(parsed.providers.front().files.size() == 2);
    TEST_ASSERT(parsed.providers.front().files[0].typeId == "hex.builtin.bookmarks");
    TEST_ASSERT(parsed.providers.front().files[1].typeId == "hex.builtin.custom-encoding");
    TEST_ASSERT(parsed.providers.front().patches.at(16) == 0xFF);
    TEST_ASSERT(parsed.projectFiles.size() == 1);
    TEST_ASSERT(parsed.projectFiles.front().name == "legacy-provider-7-patches.json");

    const auto importedPath = std::filesystem::path(
        parsed.providers.front().descriptor["settings"]["path"].get<std::string>());
    TEST_ASSERT(importedPath == (projectPath.parent_path() / "data.bin").lexically_normal());

    const auto projectFolder = std::filesystem::current_path() / "legacy_folder.hexproj";
    std::filesystem::remove_all(projectFolder);
    std::filesystem::create_directory(projectFolder);
    TEST_ASSERT(!isLegacyProjectFile(projectFolder));

    std::filesystem::remove(projectPath);
    std::filesystem::remove(projectFolder);
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/ImportLegacy") {
    INIT_PLUGIN("Built-in");

    const auto root = std::filesystem::current_path() / "legacy_project_import";
    const auto projectPath = std::filesystem::current_path() / "legacy_project_import.hexproj";
    const auto sourcePath = std::filesystem::current_path() / "legacy_project_import.bin";
    std::filesystem::remove_all(root);
    std::filesystem::remove(projectPath);
    std::filesystem::remove(sourcePath);
    std::filesystem::create_directory(root);
    wolv::io::File(sourcePath, wolv::io::File::Mode::Create).writeVector({ 0x01, 0x02, 0x03 });

    nlohmann::json descriptor = {
        { "type", "hex.builtin.provider.file" },
        { "settings", {
            { "baseAddress", 0 },
            { "currPage", 0 },
            { "path", sourcePath.string() }
        } }
    };
    const nlohmann::json excludedDescriptor = {
        { "type", "hex.builtin.provider.mem_file" },
        { "settings", {
            { "baseAddress", 0 },
            { "currPage", 0 },
            { "data", std::vector<u8> { 0x04 } },
            { "name", "Excluded" },
            { "readOnly", true }
        } }
    };
    {
        Tar tar(projectPath, Tar::Mode::Create);
        nlohmann::json manifest;
        manifest["providers"] = std::vector<u32> { 11, 12 };
        tar.writeString("IMHEX_METADATA", "HEX\n1.39.0");
        tar.writeString("providers/providers.json", manifest.dump());
        tar.writeString("providers/11.json", descriptor.dump());
        tar.writeString("providers/12.json", excludedDescriptor.dump());
        tar.writeString("11/bookmarks.json", R"({"bookmarks":[]})");
        tar.writeString("11/pattern_source_code.hexpat", "//+-#:legacy-fold-state\nu8 legacy @ 0;");
        tar.writeString("12/bookmarks.json", R"({"bookmarks":["excluded"]})");
    }

    TEST_ASSERT(project::createEmptyProject(root).empty());
    const auto imported = importLegacyProject(projectPath);
    TEST_ASSERT(imported.success, "{}", imported.error);
    TEST_ASSERT(imported.importedProviderCount == 2);
    TEST_ASSERT(imported.importedFileCount == 4);
    TEST_ASSERT(imported.failedProviderIds.empty());

    const auto providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 2);
    const auto importedFile = std::ranges::find_if(providers, [](const auto *provider) { return provider->getID() == 11; });
    const auto importedMemoryFile = std::ranges::find_if(providers, [](const auto *provider) { return provider->getID() == 12; });
    TEST_ASSERT(importedFile != providers.end());
    TEST_ASSERT(importedMemoryFile != providers.end());
    TEST_ASSERT((*importedFile)->getActualSize() == 3);
    const auto *filePicker = dynamic_cast<prv::IProviderFilePicker *>(*importedMemoryFile);
    TEST_ASSERT(filePicker != nullptr);
    TEST_ASSERT(!(*importedMemoryFile)->isWritable());
    TEST_ASSERT(filePicker->getPickedPath() == root / "Excluded-12.bin");
    TEST_ASSERT(wolv::io::File(filePicker->getPickedPath(), wolv::io::File::Mode::Read).readVector() == std::vector<u8>({ 0x04 }));

    const auto projectSettings = nlohmann::json::parse(
        wolv::io::File(root / ".imhex/project.json", wolv::io::File::Mode::Read).readString());
    const auto providerId = std::to_string((*importedFile)->getID());
    const auto relativePath = std::filesystem::path(
        projectSettings["associations"][providerId]["hex.builtin.bookmarks"].get<std::string>());
    TEST_ASSERT(std::filesystem::is_regular_file(root / relativePath));
    TEST_ASSERT(wolv::io::File(root / relativePath, wolv::io::File::Mode::Read).readString() == R"({"bookmarks":[]})");
    const auto patternBinding = FileBackedProviderDataRegistry::getBinding(*importedFile, "hex.builtin.pattern-source");
    TEST_ASSERT(patternBinding.has_value());
    TEST_ASSERT(wolv::io::File(*patternBinding, wolv::io::File::Mode::Read).readString() == "u8 legacy @ 0;");
    TEST_ASSERT(ProjectManager::store());
    TEST_ASSERT(wolv::io::File(*patternBinding, wolv::io::File::Mode::Read).readString() == "u8 legacy @ 0;");
    TEST_ASSERT(std::filesystem::is_regular_file(root / "Excluded-12.hexbm"));
    TEST_ASSERT(wolv::io::File(root / "Excluded-12.hexbm", wolv::io::File::Mode::Read).readString() == R"({"bookmarks":["excluded"]})");
    TEST_ASSERT(project::moveProjectEntry("Excluded-12.bin", "Renamed-Excluded-12.bin"));
    TEST_ASSERT(filePicker->getPickedPath() == root / "Renamed-Excluded-12.bin");
    TEST_ASSERT(!(*importedMemoryFile)->isWritable());

    std::filesystem::remove(projectPath);
    std::filesystem::remove(sourcePath);
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/MigrateLegacy") {
    INIT_PLUGIN("Built-in");

    const auto root = std::filesystem::current_path() / "legacy_project_migrated";
    const auto projectPath = std::filesystem::current_path() / "legacy_project_migration.hexproj";
    const auto sourcePath = std::filesystem::current_path() / "legacy_project_migration.bin";
    std::filesystem::remove_all(root);
    std::filesystem::remove(projectPath);
    std::filesystem::remove(sourcePath);
    std::filesystem::create_directory(root);
    wolv::io::File(sourcePath, wolv::io::File::Mode::Create).writeVector({ 0xCA, 0xFE });

    const nlohmann::json descriptor = {
        { "type", "hex.builtin.provider.file" },
        { "settings", {
            { "baseAddress", 0 },
            { "currPage", 0 },
            { "path", sourcePath.string() }
        } }
    };
    {
        Tar tar(projectPath, Tar::Mode::Create);
        nlohmann::json manifest;
        manifest["providers"] = std::vector<u32> { 17 };
        tar.writeString("IMHEX_METADATA", "HEX\n1.39.0");
        tar.writeString("providers/providers.json", manifest.dump());
        tar.writeString("providers/17.json", descriptor.dump());
        tar.writeString("17/bookmarks.json", R"({"bookmarks":[]})");
    }

    const auto migrated = migrateLegacyProject(projectPath, root);
    TEST_ASSERT(migrated.success, "{}", migrated.error);
    TEST_ASSERT(ProjectManager::isFolderProject());
    TEST_ASSERT(ProjectManager::getPath() == root);
    TEST_ASSERT(std::filesystem::is_regular_file(root / ".imhex/project.json"));
    TEST_ASSERT(std::filesystem::is_regular_file(root / ".imhex/providers/providers.json"));
    TEST_ASSERT(migrated.importedProviderCount == 1);
    TEST_ASSERT(migrated.importedFileCount == 1);

    const auto providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 1);
    TEST_ASSERT(providers.front()->getActualSize() == 2);
    TEST_ASSERT(std::filesystem::is_regular_file(projectPath));

    TEST_ASSERT(ProjectManager::store());
    TEST_ASSERT(ProjectManager::load(root));
    const auto reopenedProviders = ImHexApi::Provider::getProviders();
    TEST_ASSERT(reopenedProviders.size() == 1);
    TEST_ASSERT(reopenedProviders.front()->getID() == 17);
    TEST_ASSERT(reopenedProviders.front()->getActualSize() == 2);

    TEST_ASSERT(project::createEmptyProject(root) == std::string("hex.builtin.popup.error.project.create.metadata_exists"_lang));

    std::filesystem::remove(projectPath);
    std::filesystem::remove(sourcePath);
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/ProviderOpenState") {
    INIT_PLUGIN("Built-in");

    const auto root = std::filesystem::current_path() / "project_provider_open_state";
    const auto backupRoot = std::filesystem::current_path() / "project_provider_open_state_backup";
    const auto metadataRoot = root / ".imhex";
    const auto providersRoot = metadataRoot / "providers";
    std::filesystem::remove_all(root);
    std::filesystem::remove_all(backupRoot);
    std::filesystem::create_directories(providersRoot);

    const auto makeDescriptor = [](const std::string &name, const std::string &path) {
        return nlohmann::json {
            { "type", "hex.builtin.provider.file" },
            { "settings", {
                { "baseAddress", 0 },
                { "currPage", 0 },
                { "displayName", name },
                { "path", path }
            } }
        };
    };

    wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Create)
        .writeString(R"({"version":1,"associations":{}})");
    wolv::io::File(providersRoot / "providers.json", wolv::io::File::Mode::Create)
        .writeString(R"({"providers":[41,42,43,100],"closedProviders":[100]})");
    for (const auto id : { 41, 42 }) {
        const auto fileName = fmt::format("open-{}.bin", id);
        wolv::io::File(root / fileName, wolv::io::File::Mode::Create).writeVector({ 0x01 });
        wolv::io::File(providersRoot / fmt::format("{}.json", id), wolv::io::File::Mode::Create)
            .writeString(makeDescriptor(fmt::format("Provider {}", id), fileName).dump());
    }
    wolv::io::File(providersRoot / "43.json", wolv::io::File::Mode::Create).writeString(nlohmann::json {
        { "type", "hex.builtin.provider.null" },
        { "settings", nlohmann::json::object() }
    }.dump());
    wolv::io::File(root / "closed.bin", wolv::io::File::Mode::Create).writeVector({ 0xAA });
    wolv::io::File(providersRoot / "100.json", wolv::io::File::Mode::Create).writeString(nlohmann::json {
        { "type", "hex.builtin.provider.file" },
        { "settings", {
            { "baseAddress", 0 },
            { "currPage", 0 },
            { "path", "closed.bin" }
        } }
    }.dump());

    TEST_ASSERT(ProjectManager::load(root));
    auto providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 2);
    TEST_ASSERT(std::ranges::none_of(providers, [](const auto *provider) { return provider->getID() == 100; }));
    TEST_ASSERT(std::ranges::none_of(providers, [](const auto *provider) { return provider->getID() == 43; }));

    auto temporaryProvider = ImHexApi::Provider::createProvider("hex.builtin.provider.null"_unlocalized, true);
    TEST_ASSERT(temporaryProvider->getID() > 100);
    EventProviderOpened::post(temporaryProvider.get());
    TEST_ASSERT(ImHexApi::Bookmarks::add(0, 1, "Excluded provider bookmark", "", 0) != 0);
    TEST_ASSERT(ProjectManager::store());
    const auto bookmarkPath = FileBackedProviderDataRegistry::getBinding(temporaryProvider.get(), "hex.builtin.bookmarks");
    TEST_ASSERT(bookmarkPath.has_value());
    TEST_ASSERT(std::filesystem::is_regular_file(*bookmarkPath));
    TEST_ASSERT(!wolv::io::File(*bookmarkPath, wolv::io::File::Mode::Read).readString().empty());
    const auto manifestAfterBookmark = nlohmann::json::parse(
        wolv::io::File(providersRoot / "providers.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(!manifestAfterBookmark["providers"].get<std::set<u32>>().contains(temporaryProvider->getID()));
    ImHexApi::Provider::remove(temporaryProvider.get(), true);

    TEST_ASSERT(ProjectManager::store(backupRoot, false));
    const auto backupManifest = nlohmann::json::parse(
        wolv::io::File(backupRoot / ".imhex/providers/providers.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(backupManifest["providers"].get<std::set<u32>>() == std::set<u32>({ 41, 42, 100 }));
    TEST_ASSERT(!std::filesystem::exists(backupRoot / ".imhex/providers/43.json"));
    const auto backupClosedSettings = nlohmann::json::parse(
        wolv::io::File(backupRoot / ".imhex/providers/100.json", wolv::io::File::Mode::Read).readString());
    const auto expectedBackupPath = std::filesystem::proximate(root / "closed.bin", backupRoot);
    const auto actualBackupPath = std::filesystem::path(backupClosedSettings["settings"]["path"].get<std::string>());
    TEST_ASSERT(actualBackupPath == expectedBackupPath, "{} != {}", actualBackupPath.string(), expectedBackupPath.string());
    const auto canonicalClosedSettings = nlohmann::json::parse(
        wolv::io::File(providersRoot / "100.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(canonicalClosedSettings["settings"]["path"] == "closed.bin");
    TEST_ASSERT(project::moveProjectEntry("closed.bin", "renamed-closed.bin"));
    const auto renamedClosedSettings = nlohmann::json::parse(
        wolv::io::File(providersRoot / "100.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(renamedClosedSettings["settings"]["path"] == "renamed-closed.bin");

    const recent::RecentEntry closedRecentEntry {
        .displayName = "renamed-closed.bin",
        .type = "hex.builtin.provider.file",
        .entryFilePath = {},
        .data = {
            { "baseAddress", 0 },
            { "currPage", 0 },
            { "path", (root / "renamed-closed.bin").string() }
        }
    };
    recent::loadRecentEntry(closedRecentEntry);
    providers = ImHexApi::Provider::getProviders();
    const auto reopenedProvider = std::ranges::find_if(providers, [](const auto *provider) { return provider->getID() == 100; });
    TEST_ASSERT(reopenedProvider != providers.end());
    TEST_ASSERT(providers.size() == 3);
    recent::loadRecentEntry(closedRecentEntry);
    TEST_ASSERT(ImHexApi::Provider::get()->getID() == 100);
    TEST_ASSERT(ImHexApi::Provider::getProviders().size() == 3);
    ImHexApi::Provider::remove(*reopenedProvider, true);
    providers = ImHexApi::Provider::getProviders();

    const auto providerToClose = *std::ranges::find_if(providers, [](const auto *provider) { return provider->getID() == 42; });
    providerToClose->resize(3);
    ImHexApi::Provider::resetDataDirty();
    ImHexApi::Provider::remove(providerToClose, true);
    TEST_ASSERT(ProjectManager::store());

    auto manifest = nlohmann::json::parse(
        wolv::io::File(providersRoot / "providers.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(manifest["providers"].get<std::set<u32>>() == std::set<u32>({ 41, 42, 100 }));
    TEST_ASSERT(manifest["closedProviders"].get<std::set<u32>>() == std::set<u32>({ 42, 100 }));
    const auto closedProviderSettings = nlohmann::json::parse(
        wolv::io::File(providersRoot / "42.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(closedProviderSettings["settings"]["path"] == "open-42.bin");

    TEST_ASSERT(ProjectManager::load(root));
    providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 1);
    TEST_ASSERT(providers.front()->getID() == 41);

    const auto validManifest = manifest;
    manifest.erase("closedProviders");
    wolv::io::File(providersRoot / "providers.json", wolv::io::File::Mode::Create).writeString(manifest.dump());
    TEST_ASSERT(!ProjectManager::load(root));
    providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 1);

    wolv::io::File(providersRoot / "providers.json", wolv::io::File::Mode::Create).writeString(validManifest.dump());
    auto projectSettings = nlohmann::json::parse(
        wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Read).readString());
    const auto validProjectSettings = projectSettings;
    projectSettings["version"] = 2;
    wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Create).writeString(projectSettings.dump());
    TEST_ASSERT(!ProjectManager::load(root));

    projectSettings = validProjectSettings;
    projectSettings.erase("associations");
    wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Create).writeString(projectSettings.dump());
    TEST_ASSERT(!ProjectManager::load(root));

    projectSettings = validProjectSettings;
    projectSettings["associations"]["41"]["hex.builtin.pattern-source"] = {
        { "kind", "link" },
        { "path", "relative.hexpat" }
    };
    wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Create).writeString(projectSettings.dump());
    TEST_ASSERT(!ProjectManager::load(root));

    wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Create).writeString(validProjectSettings.dump());
    TEST_ASSERT(ProjectManager::load(root));
    providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 1);

    project::ImportedProvider unavailableProvider {
        .id = 200,
        .descriptor = {
            { "type", "hex.test.provider.unavailable" },
            { "settings", nlohmann::json::object() }
        },
        .files = {},
        .patches = {},
    };
    const auto importResult = project::importProviders({ std::move(unavailableProvider) });
    TEST_ASSERT(importResult.success);
    TEST_ASSERT(importResult.failedProviderIds == std::vector<u32>({ 200 }));
    auto postImportProvider = ImHexApi::Provider::createProvider("hex.builtin.provider.null"_unlocalized, true);
    TEST_ASSERT(postImportProvider->getID() > 200);

    const auto localPath = root / "project-local.bin";
    wolv::io::File(localPath, wolv::io::File::Mode::Create).writeVector({ 0x01 });
    auto localProvider = ImHexApi::Provider::createProvider("hex.builtin.provider.file"_unlocalized, true);
    auto *localFilePicker = dynamic_cast<prv::IProviderFilePicker *>(localProvider.get());
    TEST_ASSERT(localFilePicker != nullptr);
    localFilePicker->setPickedPath(localPath);
    TEST_ASSERT(localProvider->open().isSuccess());
    EventProviderOpened::post(localProvider.get());

    std::set<u32> patternSourceChanges;
    u8 patternSourceListener = 0;
    EventFileBackedProviderDataChanged::subscribe(&patternSourceListener, [&](prv::Provider *provider, FileBackedProviderDataBase *data) {
        if (data->getType().typeId == "hex.builtin.pattern-source")
            patternSourceChanges.insert(provider->getID());
    });
    ImHexApi::Provider::setCurrentProvider(localProvider.get());
    RequestSetPatternLanguageCode::post("u8 cli_test @ 0x00;");
    EventFileBackedProviderDataChanged::unsubscribe(&patternSourceListener);
    TEST_ASSERT(patternSourceChanges == std::set<u32>({ localProvider->getID() }));

    const auto linkedPatternPath = backupRoot / "linked-pattern.hexpat";
    wolv::io::File(linkedPatternPath, wolv::io::File::Mode::Create).writeString("u8 linked @ 0x00;");
    TEST_ASSERT(FileBackedProviderDataRegistry::bind(localProvider.get(), "hex.builtin.pattern-source", linkedPatternPath));
    TEST_ASSERT(ProjectManager::store());
    const auto linkedProjectSettings = nlohmann::json::parse(
        wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Read).readString());
    const auto &linkedPattern = linkedProjectSettings["associations"][std::to_string(localProvider->getID())]["hex.builtin.pattern-source"];
    TEST_ASSERT(linkedPattern["kind"] == "link");
    TEST_ASSERT(std::filesystem::path(linkedPattern["path"].get<std::string>()) == linkedPatternPath);
    const auto manifestWithLocalFile = nlohmann::json::parse(
        wolv::io::File(providersRoot / "providers.json", wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(manifestWithLocalFile["providers"].get<std::set<u32>>().contains(localProvider->getID()));

    TEST_ASSERT(project::moveProjectEntry("project-local.bin", "renamed-project-local.bin"));
    const auto renamedLocalPath = root / "renamed-project-local.bin";
    TEST_ASSERT(!std::filesystem::exists(localPath));
    TEST_ASSERT(std::filesystem::is_regular_file(renamedLocalPath));
    TEST_ASSERT(localFilePicker->getPickedPath() == renamedLocalPath);
    const u8 renamedValue = 0xA5;
    localProvider->write(0, &renamedValue, sizeof(renamedValue));
    TEST_ASSERT(localFilePicker->flushFile());
    TEST_ASSERT(wolv::io::File(renamedLocalPath, wolv::io::File::Mode::Read).readVector() == std::vector<u8>({ renamedValue }));
    const auto renamedProviderSettings = nlohmann::json::parse(
        wolv::io::File(providersRoot / fmt::format("{}.json", localProvider->getID()), wolv::io::File::Mode::Read).readString());
    TEST_ASSERT(renamedProviderSettings["settings"]["path"] == "renamed-project-local.bin");

    const auto linkedProviderId = localProvider->getID();
    localProvider.reset();
    TEST_ASSERT(ProjectManager::load(root));
    const auto reloadedProviders = ImHexApi::Provider::getProviders();
    const auto linkedProvider = std::ranges::find_if(reloadedProviders, [linkedProviderId](const auto *provider) {
        return provider->getID() == linkedProviderId;
    });
    TEST_ASSERT(linkedProvider != reloadedProviders.end());
    const auto restoredPatternBinding = FileBackedProviderDataRegistry::getBinding(*linkedProvider, "hex.builtin.pattern-source");
    TEST_ASSERT(restoredPatternBinding.has_value());
    TEST_ASSERT(*restoredPatternBinding == linkedPatternPath);

    std::error_code removeError;
    std::filesystem::remove(linkedPatternPath, removeError);
    TEST_ASSERT(!removeError);
    TEST_ASSERT(ProjectManager::load(root));
    const auto providersWithMissingLink = ImHexApi::Provider::getProviders();
    const auto providerWithMissingLink = std::ranges::find_if(providersWithMissingLink, [linkedProviderId](const auto *provider) {
        return provider->getID() == linkedProviderId;
    });
    TEST_ASSERT(providerWithMissingLink != providersWithMissingLink.end());
    TEST_ASSERT(!FileBackedProviderDataRegistry::getBinding(*providerWithMissingLink, "hex.builtin.pattern-source").has_value());

    ImHexApi::Provider::setCurrentProvider(*providerWithMissingLink);
    RequestSetPatternLanguageCode::post("u8 detached @ 0x00;");
    TEST_ASSERT(ProjectManager::store());
    const auto detachedProjectSettings = nlohmann::json::parse(
        wolv::io::File(metadataRoot / "project.json", wolv::io::File::Mode::Read).readString());
    const auto &detachedPattern = detachedProjectSettings["associations"][std::to_string(linkedProviderId)]["hex.builtin.pattern-source"];
    TEST_ASSERT(detachedPattern.is_string());
    const auto detachedPatternPath = root / detachedPattern.get<std::string>();
    TEST_ASSERT(wolv::io::File(detachedPatternPath, wolv::io::File::Mode::Read).readString() == "u8 detached @ 0x00;");

    TEST_SUCCESS();
};

TEST_SEQUENCE("PatternLanguage/ReadStringDecodesPragmaEncoding") {
    INIT_PLUGIN("Built-in");

    // Only the bytes this test reads. The real table needs ImHex-Patterns, which a test build may not have.
    const auto dataRoot = std::filesystem::current_path() / "read_string_test";
    std::filesystem::remove_all(dataRoot);
    std::filesystem::create_directories(dataRoot / "encodings");
    wolv::io::File(dataRoot / "encodings" / "macintosh.tbl", wolv::io::File::Mode::Create).writeString("48=H\n69=i\n6E=n\n6B=k\n73=s\nD5=\u2019\n");
    ImHexApi::System::setAdditionalFolderPaths({ dataRoot });

    const auto providerPath = std::filesystem::current_path() / "read_string_test.bin";
    std::filesystem::remove(providerPath);
    wolv::io::File(providerPath, wolv::io::File::Mode::Create).writeVector({ 0x48, 0x69, 0x6E, 0x6B, 0xD5, 0x73 });

    auto providerPtr = openProjectTestFile(providerPath);
    TEST_ASSERT(providerPtr != nullptr);
    auto &provider = *providerPtr;

    pl::PatternLanguage runtime;
    ContentRegistry::PatternLanguage::configureRuntime(runtime, &provider);

    // An out variable cannot carry the result. Its value is decoded again under the pragma.
    const auto result = runtime.executeString(R"(
        #pragma encoding macintosh

        if (builtin::std::mem::read_string(0, 6) != "Hink\u2019s")
            builtin::std::error("macintosh bytes did not decode");
        if (builtin::std::mem::read_string(0, 6, 0, "UTF-8") != "\x48\x69\x6E\x6B\xD5\x73")
            builtin::std::error("UTF-8 did not give raw bytes");
    )");
    TEST_ASSERT(result == 0, "{}", runtime.getEvalError().has_value() ? runtime.getEvalError()->message : "compile error");

    ImHexApi::System::setAdditionalFolderPaths({ });
    std::filesystem::remove_all(dataRoot);

    // Windows cannot delete a file that is still open.
    provider.close();
    ImHexApi::Provider::remove(&provider, true);
    std::error_code removeError;
    std::filesystem::remove(providerPath, removeError);
    TEST_SUCCESS();
};
