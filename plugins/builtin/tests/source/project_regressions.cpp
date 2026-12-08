#include <hex/test/tests.hpp>
#include <hex/api/events/events_provider.hpp>
#include <hex/api/events/requests_lifecycle.hpp>
#include <hex/api/imhex_api/messaging.hpp>
#include <hex/api/imhex_api/provider.hpp>
#include <hex/api/project_manager.hpp>
#include <hex/api/task_manager.hpp>
#include <hex/providers/file_backed_provider_data.hpp>

#include <content/global_actions.hpp>
#include <content/command_line_interface.hpp>
#include <content/project.hpp>
#include <content/recent.hpp>
#include <content/project/internal.hpp>

#include <wolv/io/file.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <thread>

using namespace hex;
using namespace hex::plugin::builtin;
using namespace std::chrono_literals;

namespace {

    // Retain fixtures under the build directory for inspection after a failure.
    // Each test owns only its explicitly named subdirectory.
    struct ProjectFixture {
        std::fs::path directory, root, external;

        explicit ProjectFixture(const char *name)
            : directory(std::fs::current_path() / "project-tests" / name),
              root(directory / "project"), external(directory / "external") {
            std::fs::remove_all(directory);
            std::fs::create_directories(root);
            std::fs::create_directories(external);
        }

        static std::fs::path write(const std::fs::path &path, const std::string &contents) {
            std::fs::create_directories(path.parent_path());
            wolv::io::File file(path, wolv::io::File::Mode::Create);
            if (!file.isValid() || file.writeString(contents) != static_cast<i64>(contents.size()) || !file.flush())
                return {};
            return path;
        }

        static std::string read(const std::fs::path &path) {
            return wolv::io::File(path, wolv::io::File::Mode::Read).readString();
        }

        static nlohmann::json json(const std::fs::path &path) {
            return nlohmann::json::parse(read(path));
        }

        static std::shared_ptr<prv::Provider> open(const std::fs::path &path) {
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

        static bool makeProject(const std::fs::path &path) {
            return !write(path / ".imhex/project.json", R"({"version":1,"associations":{}})").empty() &&
                !write(path / ".imhex/providers/providers.json", R"({"providers":[],"closedProviders":[]})").empty();
        }
    };

    auto makeAnalysis() {
        return FileBackedProviderData<std::string>({
            .typeId = "hex.test.project-analysis",
            .displayName = "hex.ui.common.file"_unlocalized,
            .displayIcon = "",
            .extensions = { { "Test Analysis", "projecttest" } },
            .encode = [](const std::string &value) { return std::vector<u8>(value.begin(), value.end()); },
            .decode = [](std::span<const u8> bytes) -> std::optional<std::string> {
                return std::string(bytes.begin(), bytes.end());
            }
        });
    }

    bool waitUntil(const std::function<bool()> &predicate, std::chrono::milliseconds timeout = 5s) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        do {
            TaskManager::collectGarbage();
            TaskManager::runDeferredCalls();
            // Pump only project storage. EventFrameEnd also draws global UI,
            // which requires an actual application frame and belongs in UI tests.
            project::impl::processScheduledProjectMetadataSave();
            if (predicate())
                return true;
            std::this_thread::sleep_for(5ms);
        } while (std::chrono::steady_clock::now() < deadline);
        return false;
    }

    std::fs::path descriptorPath(const ProjectFixture &fixture, u32 id) {
        return fixture.root / ".imhex/providers" / fmt::format("{}.json", id);
    }

}

TEST_SEQUENCE("Project/CommandLineOpen") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("command-line-open");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.external / "source.bin", "original"));
    TEST_ASSERT(source != nullptr);
    const auto id = source->getID();
    TEST_ASSERT(ProjectManager::store());
    ProjectManager::clearPath();
    ImHexApi::Provider::remove(source.get(), true);
    source.reset();

    // Simulate the main-instance messaging transport while exercising the CLI handler.
    const auto subscription = SendMessageToMainInstance::subscribe([](const std::string &name, const std::vector<u8> &data) {
        ImHexApi::Messaging::impl::runHandler(name, data);
    });
    const std::vector<std::string> args = { fixture.root.string() };
    handleOpenCommand(args);
    EventManager::unsubscribe(subscription);

    TEST_ASSERT(waitUntil([&] { return ProjectManager::getPath() == fixture.root; }));
    const auto providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 1);
    TEST_ASSERT(providers.front()->getID() == id);
    TEST_ASSERT(providers.front()->getActualSize() == 8);
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/CommandLineOpenFile") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("command-line-open-file");
    const auto path = ProjectFixture::write(fixture.external / "source.bin", "original");
    TEST_ASSERT(!path.empty());

    // Simulate the main-instance messaging transport while exercising the CLI handler.
    const auto subscription = SendMessageToMainInstance::subscribe([](const std::string &name, const std::vector<u8> &data) {
        ImHexApi::Messaging::impl::runHandler(name, data);
    });
    const std::vector<std::string> args = { path.string() };
    handleOpenCommand(args);
    EventManager::unsubscribe(subscription);

    TEST_ASSERT(waitUntil([] { return !ImHexApi::Provider::getProviders().empty() && TaskManager::getRunningTaskCount() == 0; }));
    const auto providers = ImHexApi::Provider::getProviders();
    TEST_ASSERT(providers.size() == 1);
    auto *provider = providers.front();
    const auto *file = dynamic_cast<prv::IProviderFilePicker *>(provider);
    TEST_ASSERT(file != nullptr && file->getPickedPath() == path);
    TEST_ASSERT(provider->isAvailable() && provider->getActualSize() == 8);
    std::array<char, 8> bytes {};
    provider->read(0, bytes.data(), bytes.size());
    TEST_ASSERT(std::string(bytes.begin(), bytes.end()) == "original");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/CreatePreservesExistingProject") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("create-preserves-existing");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.external / "source.bin", "original"));
    TEST_ASSERT(source != nullptr);
    TEST_ASSERT(ProjectManager::store());
    const auto settings = ProjectFixture::read(fixture.root / ".imhex/project.json");
    const auto manifest = ProjectFixture::read(fixture.root / ".imhex/providers/providers.json");
    TEST_ASSERT(!project::createEmptyProject(fixture.root).empty());
    TEST_ASSERT(ProjectFixture::read(fixture.root / ".imhex/project.json") == settings);
    TEST_ASSERT(ProjectFixture::read(fixture.root / ".imhex/providers/providers.json") == manifest);
    TEST_ASSERT(ImHexApi::Provider::get() == source.get());
    TEST_ASSERT(!project::createEmptyProject({}).empty());
    const auto notDirectory = ProjectFixture::write(fixture.directory / "not-a-folder", "keep");
    TEST_ASSERT(!project::createEmptyProject(notDirectory).empty());
    TEST_ASSERT(ProjectFixture::read(notDirectory) == "keep");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/InvalidLoadPreservesSession") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("invalid-load");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.root / "source.bin", "original"));
    TEST_ASSERT(source != nullptr);
    const u8 changed = 0xAB;
    source->write(0, &changed, 1);
    const auto target = fixture.directory / "invalid";
    const std::vector<std::pair<std::string, std::string>> invalidSettings = {
        { "{", R"({"providers":[],"closedProviders":[]})" },
        { R"({"version":999,"associations":{}})", R"({"providers":[],"closedProviders":[]})" },
        { R"({"version":1,"associations":{"1":{"test":"../escape"}}})", R"({"providers":[],"closedProviders":[]})" },
        { R"({"version":1,"associations":{}})", R"({"providers":[1,1],"closedProviders":[]})" },
        { R"({"version":1,"associations":{}})", R"({"providers":[],"closedProviders":[1]})" },
        { R"({"version":1,"associations":{}})", R"({"providers":[],"closedProviders":[],"activeProvider":1})" },
        { R"({"version":1,"associations":{}})", "not json" }
    };
    for (const auto &[settings, manifest] : invalidSettings) {
        ProjectFixture::write(target / ".imhex/project.json", settings);
        ProjectFixture::write(target / ".imhex/providers/providers.json", manifest);
        TEST_ASSERT(!ProjectManager::load(target));
        TEST_ASSERT(ProjectManager::getPath() == fixture.root);
        TEST_ASSERT(ImHexApi::Provider::get() == source.get());
        TEST_ASSERT(source->isDataDirty());
        u8 current = 0;
        source->read(0, &current, 1);
        TEST_ASSERT(current == changed);
        TEST_ASSERT(ProjectFixture::read(fixture.root / "source.bin") == "original");
    }
    TEST_SUCCESS();
};

#if defined(OS_LINUX)
TEST_SEQUENCE("Project/RecoverMissingSource") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("recover-missing-source");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto analysis = makeAnalysis();
    const auto sourcePath = ProjectFixture::write(fixture.external / "recover-missing-source.bin", "original");
    auto missing = ProjectFixture::open(sourcePath);
    auto healthy = ProjectFixture::open(ProjectFixture::write(fixture.root / "healthy.bin", "healthy"));
    TEST_ASSERT(missing != nullptr && healthy != nullptr);
    const auto missingId = missing->getID(), healthyId = healthy->getID();
    const auto analysisPath = ProjectFixture::write(fixture.root / "source.projecttest", "saved analysis");
    TEST_ASSERT(analysis.bind(missing.get(), analysisPath));
    TEST_ASSERT(ProjectManager::store());

    // Stop watching the backing file before moving it offline.
    missing->close();
    missing.reset();
    healthy.reset();
    const auto offlinePath = fixture.external / "offline.bin";
    std::fs::rename(sourcePath, offlinePath);
    TEST_ASSERT(ProjectManager::load(fixture.root));
    auto *degradedSource = project::impl::getProviderById(healthyId);
    TEST_ASSERT(degradedSource != nullptr && degradedSource->isReadable());
    TEST_ASSERT(project::impl::getProviderById(missingId) == nullptr);
    TEST_ASSERT(project::impl::state().failedProviderIds.contains(missingId));

    // Change the healthy source's settings to prove the degraded save reached disk.
    constexpr u64 savedBaseAddress = 0x4000;
    degradedSource->setBaseAddress(savedBaseAddress);
    TEST_ASSERT(ProjectManager::store());
    TEST_ASSERT(ProjectManager::load(fixture.root));
    auto *healthySource = project::impl::getProviderById(healthyId);
    TEST_ASSERT(healthySource != nullptr && healthySource->isReadable());
    TEST_ASSERT(healthySource->getBaseAddress() == savedBaseAddress);
    TEST_ASSERT(project::impl::state().failedProviderIds.contains(missingId));

    std::fs::rename(offlinePath, sourcePath);
    TEST_ASSERT(project::impl::openStoredProjectProvider(missingId).isSuccess());
    auto *recovered = project::impl::getProviderById(missingId);
    TEST_ASSERT(recovered != nullptr && recovered->isReadable() && recovered->getActualSize() == 8);
    std::array<char, 8> recoveredBytes {};
    recovered->read(0, recoveredBytes.data(), recoveredBytes.size());
    TEST_ASSERT(std::string(recoveredBytes.begin(), recoveredBytes.end()) == "original");
    TEST_ASSERT(analysis.getBinding(recovered) == analysisPath);
    TEST_ASSERT(analysis.get(recovered) == "saved analysis");
    TEST_ASSERT(!project::impl::state().failedProviderIds.contains(missingId));

    TEST_ASSERT(project::impl::getProviderById(healthyId) == healthySource);
    TEST_ASSERT(healthySource->isReadable() && healthySource->getActualSize() == 7);
    std::array<char, 7> healthyBytes {};
    healthySource->read(savedBaseAddress, healthyBytes.data(), healthyBytes.size());
    TEST_ASSERT(std::string(healthyBytes.begin(), healthyBytes.end()) == "healthy");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/QuarantineCorruptScratch") {
    // Only exercise the scratch session under the test runner's isolated profile.
    const auto scratch = ProjectManager::getTemporaryProjectPath();
    const auto relative = scratch.lexically_relative(std::filesystem::current_path() / "test-config");
    TEST_ASSERT(!relative.empty() && !relative.is_absolute());
    for (const auto &part : relative)
        TEST_ASSERT(part != "..");
    const auto config = scratch.parent_path();
    INIT_PLUGIN("Built-in");

    const auto existing = config / "default_project.corrupt";
    const auto quarantined = config / "default_project.corrupt-1";
    for (const auto &path : { scratch, existing, quarantined })
        std::fs::remove_all(path);
    TEST_ASSERT(!ProjectFixture::write(scratch / ".imhex/project.json", "{").empty());
    TEST_ASSERT(!ProjectFixture::write(scratch / "original.bin", "original source").empty());
    TEST_ASSERT(!ProjectFixture::write(existing / "sentinel", "earlier quarantine").empty());

    TEST_ASSERT(ProjectManager::loadTemporaryProject());
    TEST_ASSERT(ProjectManager::isTemporaryProject() && ProjectManager::getPath() == scratch);
    TEST_ASSERT(ProjectFixture::read(existing / "sentinel") == "earlier quarantine");
    TEST_ASSERT(ProjectFixture::read(quarantined / ".imhex/project.json") == "{");
    TEST_ASSERT(ProjectFixture::read(quarantined / "original.bin") == "original source");
    TEST_ASSERT(!std::fs::exists(scratch / "original.bin"));

    auto source = ProjectFixture::open(ProjectFixture::write(scratch / "fresh.bin", "fresh source"));
    TEST_ASSERT(source != nullptr && source->isReadable());
    TEST_ASSERT(ProjectManager::store());
    const auto manifest = ProjectFixture::json(scratch / ".imhex/providers/providers.json");
    TEST_ASSERT(manifest.at("providers") == nlohmann::json::array({ source->getID() }));
    TEST_SUCCESS();
};
#endif

TEST_SEQUENCE("Project/MembershipPreservesAnalysis") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("membership");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto analysis = makeAnalysis();
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.external / "source.bin", "bytes"));
    TEST_ASSERT(source != nullptr);
    TEST_ASSERT(!analysis.openEditor(source.get()));
    TEST_ASSERT(analysis.prepareImportedFile(fixture.root / "original.projecttest"));
    const auto id = source->getID();
    const auto path = ProjectFixture::write(fixture.root / "original.projecttest", "working analysis");
    TEST_ASSERT(analysis.bind(source.get(), path));
    TEST_ASSERT(ProjectManager::store());
    project::impl::removeProviderFromProject(id);
    TEST_ASSERT(waitUntil([&] { return !std::fs::exists(descriptorPath(fixture, id)); }));
    TEST_ASSERT(ImHexApi::Provider::get() == source.get());
    TEST_ASSERT(analysis.getBinding(source.get()) == path);
    TEST_ASSERT(analysis.get(source.get()) == "working analysis");
    project::impl::state().projectProviderIds.insert(id);
    project::impl::scheduleProviderMetadataSave(id, true);
    TEST_ASSERT(ProjectManager::store());
    source.reset();
    TEST_ASSERT(ProjectManager::load(fixture.root));
    TEST_ASSERT(ImHexApi::Provider::get()->getID() == id);
    TEST_ASSERT(analysis.getBinding(ImHexApi::Provider::get()) == path);
    TEST_ASSERT(analysis.get() == "working analysis");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/ReopenPreservesOtherPendingAnalysis") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("reopen-pending");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto analysis = makeAnalysis();
    auto first = ProjectFixture::open(ProjectFixture::write(fixture.root / "first.bin", "a"));
    auto second = ProjectFixture::open(ProjectFixture::write(fixture.root / "second.bin", "b"));
    TEST_ASSERT(first != nullptr && second != nullptr);
    TEST_ASSERT(analysis.bind(first.get(), ProjectFixture::write(fixture.root / "first.projecttest", "saved")));
    const auto secondId = second->getID();
    TEST_ASSERT(ProjectManager::store());
    ImHexApi::Provider::remove(second.get(), true);
    second.reset();
    TEST_ASSERT(ProjectManager::store());
    analysis.set("pending", first.get());
    TEST_ASSERT(project::impl::openStoredProjectProvider(secondId).isSuccess());
    TEST_ASSERT(analysis.get(first.get()) == "pending");
    TEST_ASSERT(analysis.hasPendingData(first.get()));
    TEST_ASSERT(ProjectFixture::read(fixture.root / "first.projecttest") == "saved");
    TEST_ASSERT(ImHexApi::Provider::getProviders().size() == 2);
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/DetachMaterializesOnEdit") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("detach");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto analysis = makeAnalysis();
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.root / "source.bin", "bytes"));
    TEST_ASSERT(source != nullptr);
    const auto original = ProjectFixture::write(fixture.external / "linked.projecttest", "saved");
    TEST_ASSERT(analysis.bind(source.get(), original));
    TEST_ASSERT(ProjectManager::store());
    analysis.detach(source.get());
    TEST_ASSERT(ProjectManager::store());
    TEST_ASSERT(!analysis.isBound(source.get()));
    TEST_ASSERT(analysis.get(source.get()) == "saved");
    TEST_ASSERT(!std::fs::exists(fixture.root / "analysis"));
    analysis.set("edited", source.get());
    TEST_ASSERT(ProjectManager::store());
    const auto binding = analysis.getBinding(source.get());
    TEST_ASSERT(binding.has_value() && binding->parent_path() == fixture.root / "analysis");
    TEST_ASSERT(ProjectFixture::read(*binding) == "edited");
    TEST_ASSERT(ProjectFixture::read(original) == "saved");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/MoveGuardsPreserveFiles") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("move-guards");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    const auto original = ProjectFixture::write(fixture.root / "folder/source.bin", "original");
    const auto occupied = ProjectFixture::write(fixture.root / "occupied.bin", "keep");
    const auto outside = ProjectFixture::write(fixture.directory / "outside.bin", "outside");
    TEST_ASSERT(!project::moveProjectEntry("folder/source.bin", "occupied.bin"));
    TEST_ASSERT(!project::moveProjectEntry("folder", "folder/child"));
    TEST_ASSERT(!project::moveProjectEntry("folder/source.bin", "../outside.bin"));
    TEST_ASSERT(!project::moveProjectEntry("../outside.bin", "stolen.bin"));
    TEST_ASSERT(!project::moveProjectEntry("folder/source.bin", ".imhex/source.bin"));
    TEST_ASSERT(!project::moveProjectEntry("folder/source.bin", "folder/source.bin"));
    auto source = ProjectFixture::open(original);
    TEST_ASSERT(source != nullptr);
    const u8 changed = 0xFE;
    source->write(0, &changed, 1);
    TEST_ASSERT(!project::moveProjectEntry("folder", "moved"));
    TEST_ASSERT(!project::moveProjectEntry("folder/source.bin", "renamed.bin"));
    TEST_ASSERT(source->isDataDirty());
    TEST_ASSERT(ProjectFixture::read(original) == "original");
    TEST_ASSERT(ProjectFixture::read(occupied) == "keep");
    TEST_ASSERT(ProjectFixture::read(outside) == "outside");
    TEST_ASSERT(!std::fs::exists(fixture.root / "moved"));
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/TrashRestoreConflictsAndOrder") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("trash-conflicts");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    const auto first = ProjectFixture::write(fixture.root / "first.txt", "first");
    const auto second = ProjectFixture::write(fixture.root / "nested/second.txt", "second");
    TEST_ASSERT(project::trashProjectEntry("first.txt"));
    TEST_ASSERT(project::trashProjectEntry("nested"));
    TEST_ASSERT(!std::fs::exists(first) && !std::fs::exists(second));
    ProjectFixture::write(second, "replacement");
    TEST_ASSERT(!project::restoreLastDeletedEntry());
    TEST_ASSERT(ProjectFixture::read(second) == "replacement");
    std::fs::remove_all(fixture.root / "nested");
    TEST_ASSERT(project::restoreLastDeletedEntry());
    TEST_ASSERT(ProjectFixture::read(second) == "second");
    TEST_ASSERT(!std::fs::exists(first));
    TEST_ASSERT(project::restoreLastDeletedEntry());
    TEST_ASSERT(ProjectFixture::read(first) == "first");
    TEST_ASSERT(!project::restoreLastDeletedEntry());
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/TrashRestoresAssociationsAfterReload") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("trash-reload");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto analysis = makeAnalysis();
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.root / "source.bin", "bytes"));
    TEST_ASSERT(source != nullptr);
    const auto id = source->getID();
    const auto path = ProjectFixture::write(fixture.root / "analysis.projecttest", "recover me");
    TEST_ASSERT(analysis.bind(source.get(), path));
    TEST_ASSERT(project::trashProjectEntry("analysis.projecttest"));
    TEST_ASSERT(analysis.get(source.get()) == "recover me");
    TEST_ASSERT(ProjectManager::store());
    source.reset();
    TEST_ASSERT(ProjectManager::load(fixture.root));
    auto *restored = ImHexApi::Provider::get();
    TEST_ASSERT(restored->getID() == id);
    TEST_ASSERT(!analysis.isBound(restored));
    TEST_ASSERT(project::impl::state().associations.at(id).contains(analysis.getType().typeId));
    TEST_ASSERT(project::restoreLastDeletedEntry());
    TEST_ASSERT(analysis.isBound(restored));
    TEST_ASSERT(analysis.get(restored) == "recover me");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/ExportFailureDoesNotModifySources") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("export-failures");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.external / "source.bin", "bytes"));
    TEST_ASSERT(source != nullptr);
    const auto destination = fixture.directory / "export";
    const u8 changed = 0xAB;
    source->write(0, &changed, 1);
    TEST_ASSERT(!project::exportProject(destination).empty());
    TEST_ASSERT(!std::fs::exists(destination));
    TEST_ASSERT(ProjectFixture::read(fixture.external / "source.bin") == "bytes");
    source->markDataDirty(false);
    auto analysis = makeAnalysis();
    const auto missing = ProjectFixture::write(fixture.external / "missing.projecttest", "analysis");
    TEST_ASSERT(analysis.bind(source.get(), missing));
    TEST_ASSERT(ProjectManager::store());
    std::fs::remove(missing);
    TEST_ASSERT(!project::exportProject(destination).empty());
    TEST_ASSERT(!std::fs::exists(destination));
    TEST_ASSERT(ProjectManager::getPath() == fixture.root);
    TEST_ASSERT(ProjectFixture::read(fixture.external / "source.bin") == "bytes");
    analysis.detach(source.get());
    std::error_code symlinkError;
    std::fs::create_symlink(fixture.external / "source.bin", fixture.root / "link.bin", symlinkError);
    if (!symlinkError) {
        TEST_ASSERT(!project::exportProject(destination).empty());
        TEST_ASSERT(!std::fs::exists(destination) || std::fs::is_empty(destination));
        TEST_ASSERT(ProjectFixture::read(fixture.external / "source.bin") == "bytes");
    }
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/ExportCollisionsClosedAndSharedSources") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("export-collisions");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    ProjectFixture::write(fixture.root / "sources/shared.bin", "owned");
    auto first = ProjectFixture::open(ProjectFixture::write(fixture.external / "one/shared.bin", "one"));
    auto second = ProjectFixture::open(ProjectFixture::write(fixture.external / "two/shared.bin", "two"));
    TEST_ASSERT(first != nullptr && second != nullptr);
    auto analysis = makeAnalysis();
    const auto shared = ProjectFixture::write(fixture.external / "shared.projecttest", "shared");
    TEST_ASSERT(analysis.bind(first.get(), shared));
    TEST_ASSERT(analysis.bind(second.get(), shared));
    const auto firstId = first->getID(), secondId = second->getID();
    ImHexApi::Provider::remove(second.get(), true);
    second.reset();
    ImHexApi::Provider::setCurrentProvider(first.get());
    const auto destination = fixture.directory / "export";
    TEST_ASSERT(project::exportProject(destination).empty());
    TEST_ASSERT(ProjectFixture::read(destination / "sources/shared.bin") == "owned");
    TEST_ASSERT(ProjectFixture::read(destination / "sources/shared-1.bin") == "one");
    TEST_ASSERT(ProjectFixture::read(destination / "sources/shared-2.bin") == "two");
    const auto settings = ProjectFixture::json(destination / ".imhex/project.json");
    TEST_ASSERT(settings["associations"][std::to_string(firstId)][analysis.getType().typeId] ==
                settings["associations"][std::to_string(secondId)][analysis.getType().typeId]);
    first.reset();
    std::fs::rename(fixture.external, fixture.directory / "external-offline");
    TEST_ASSERT(ProjectManager::load(destination));
    TEST_ASSERT(ImHexApi::Provider::getProviders().size() == 1);
    TEST_ASSERT(ImHexApi::Provider::get()->getID() == firstId);
    TEST_ASSERT(analysis.get() == "shared");
    TEST_ASSERT(project::impl::openStoredProjectProvider(secondId).isSuccess());
    const auto *picker = dynamic_cast<prv::IProviderFilePicker *>(ImHexApi::Provider::get());
    TEST_ASSERT(picker != nullptr);
    TEST_ASSERT(ProjectFixture::read(picker->getPickedPath()) == "two");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/AutosaveWritesOnlyDirtyMetadata") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("granular-autosave");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto first = ProjectFixture::open(ProjectFixture::write(fixture.root / "first.bin", "one"));
    auto second = ProjectFixture::open(ProjectFixture::write(fixture.root / "second.bin", "two"));
    TEST_ASSERT(first != nullptr && second != nullptr);
    TEST_ASSERT(waitUntil([] {
        const auto &state = project::impl::state();
        return state.dirtyProviderSettings.empty() && !state.providerManifestDirty && !state.associationsDirty;
    }));
    const auto manifest = fixture.root / ".imhex/providers/providers.json";
    const auto associations = fixture.root / ".imhex/project.json";
    const auto untouched = descriptorPath(fixture, second->getID());
    const auto sentinel = std::fs::file_time_type::clock::now() - 24h;
    std::map<std::fs::path, std::fs::file_time_type> originalTimes;
    for (const auto &path : { manifest, associations, untouched }) {
        std::fs::last_write_time(path, sentinel);
        originalTimes[path] = std::fs::last_write_time(path);
    }
    first->setBaseAddress(0x4000);
    project::impl::scheduleProviderMetadataSave(first->getID());
    TEST_ASSERT(waitUntil([&] {
        return ProjectFixture::json(descriptorPath(fixture, first->getID()))["settings"]["baseAddress"] == 0x4000;
    }));
    for (const auto &path : { manifest, associations, untouched })
        TEST_ASSERT(std::fs::last_write_time(path) == originalTimes.at(path));
    TEST_ASSERT(ProjectFixture::read(fixture.root / "first.bin") == "one");
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/AutosaveRetriesAndExplicitSaveWins") {
    INIT_PLUGIN("Built-in");
    const ProjectFixture fixture("autosave-retry");
    TEST_ASSERT(project::createEmptyProject(fixture.root).empty());
    auto source = ProjectFixture::open(ProjectFixture::write(fixture.root / "source.bin", "bytes"));
    TEST_ASSERT(source != nullptr);
    TEST_ASSERT(ProjectManager::store());
    const auto descriptor = descriptorPath(fixture, source->getID());
    std::fs::remove(descriptor);
    std::fs::create_directory(descriptor); // Deterministic failure, including when run as root.
    source->setBaseAddress(0x1000);
    project::impl::scheduleProviderMetadataSave(source->getID());
    TEST_ASSERT(waitUntil([] { return !project::impl::state().metadataSaveError.empty(); }));
    std::fs::remove(descriptor);
    TEST_ASSERT(waitUntil([&] {
        return std::fs::is_regular_file(descriptor) && project::impl::state().metadataSaveError.empty();
    }));
    TEST_ASSERT(ProjectFixture::json(descriptor)["settings"]["baseAddress"] == 0x1000);
    TEST_ASSERT(waitUntil([] { return TaskManager::getRunningBackgroundTaskCount() == 0; }));
    {
        std::unique_lock lock(project::impl::projectStorageMutex());
        source->setBaseAddress(0x2000);
        project::impl::scheduleProviderMetadataSave(source->getID());
        TEST_ASSERT(waitUntil([] { return TaskManager::getRunningBackgroundTaskCount() != 0; }));
        source->setBaseAddress(0x3000);
        lock.unlock();
        TEST_ASSERT(ProjectManager::store());
    }
    TEST_ASSERT(waitUntil([] { return TaskManager::getRunningBackgroundTaskCount() == 0; }));
    TaskManager::runDeferredCalls();
    TEST_ASSERT(ProjectFixture::json(descriptor)["settings"]["baseAddress"] == 0x3000);
    TEST_ASSERT(project::impl::state().dirtyProviderSettings.empty());
    TEST_ASSERT(!source->isMetadataDirty());
    TEST_SUCCESS();
};

TEST_SEQUENCE("Project/RecentIdentityUsesFullPath") {
    const recent::RecentEntry first { .displayName = "same.bin", .type = "hex.builtin.provider.file",
        .entryFilePath = {}, .data = { { "path", "/one/same.bin" } } };
    auto second = first;
    second.data["path"] = "/two/same.bin";
    TEST_ASSERT(!(first == second));
    second.data["path"] = "/one/./same.bin";
    TEST_ASSERT(first == second);
    second.displayName = "renamed display label";
    TEST_ASSERT(first == second);
    second.type = "project";
    TEST_ASSERT(!(first == second));
    TEST_SUCCESS();
};
