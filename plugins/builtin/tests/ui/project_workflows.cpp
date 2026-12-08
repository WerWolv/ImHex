#include "ui_test_helpers.hpp"

#include <content/global_actions.hpp>
#include <content/project.hpp>
#include <content/recent.hpp>
#include <content/project/internal.hpp>

#include <hex/api/project_manager.hpp>
#include <hex/providers/file_backed_provider_data.hpp>
#include <hex/ui/popup.hpp>
#include <fonts/vscode_icons.hpp>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

namespace hex::plugin::builtin {

    using namespace ui_test;

    namespace {

        constexpr auto AnalysisType = "hex.test.project-ui-analysis";

        bool waitFor(ImGuiTestContext *ctx, const std::function<bool()> &predicate) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
            do {
                ctx->Yield();
                if (predicate())
                    return !ctx->IsError();
            } while (!ctx->IsError() && std::chrono::steady_clock::now() < deadline);
            return false;
        }

        bool idle(ImGuiTestContext *ctx) {
            return waitFor(ctx, [] { return TaskManager::getRunningTaskCount() == 0; });
        }

        std::string readFile(const std::fs::path &path) {
            const auto bytes = wolv::io::File(path, wolv::io::File::Mode::Read).readVector();
            return std::string(bytes.begin(), bytes.end());
        }

        // Keep ownership alive until deferred project teardown has completed.
        // Failures must not leave a modal or project behind for the next test.
        struct ProjectSession {
            std::shared_ptr<TestFiles> files = std::make_shared<TestFiles>();
            std::fs::path root;
            bool ready = false;
            ImGuiTestContext *context;

            explicit ProjectSession(ImGuiTestContext *ctx) : context(ctx) {
                if (!files->directory().empty()) {
                    root = files->directory() / "project";
                    ready = project::createEmptyProject(root).empty();
                }
            }

            ~ProjectSession() {
                const auto *sidebar = ImGui::FindWindowByName("SideBarWindow");
                if (!context->IsError() && sidebar != nullptr && sidebar->Active) {
                    context->SetRef("ImHexDockSpace");
                    context->ItemClick("SideBarWindows/**/" ICON_VS_NOTEBOOK);
                    context->Yield(2);
                }
                TaskManager::runWhenTasksFinished([owned = files] {
                    TaskManager::doLater([owned] {
                        const auto relative = ProjectManager::getProjectRoot().lexically_relative(owned->directory());
                        if (relative.empty() || relative.is_absolute() ||
                            std::ranges::any_of(relative, [](const auto &part) { return part == ".."; }))
                            return;
                        hex::impl::PopupBase::getOpenPopups().clear();
                        ProjectManager::clearPath();
                        EventProjectClosed::post();
                        for (auto *provider : ImHexApi::Provider::getProviders())
                            ImHexApi::Provider::remove(provider, true);
                        ProjectManager::loadTemporaryProject();
                    });
                });
            }

            std::fs::path write(const std::string &name, const std::string &contents, bool external = false) const {
                const auto path = (external ? files->directory() / "external" : root) / name;
                std::fs::create_directories(path.parent_path());
                wolv::io::File file(path, wolv::io::File::Mode::Create);
                if (!file.isValid() || file.writeString(contents) != static_cast<i64>(contents.size()) || !file.flush())
                    return {};
                return path;
            }

            std::fs::path otherProject() const {
                const auto path = files->directory() / "other-project";
                if (!project::createEmptyProject(path).empty() || !ProjectManager::load(root))
                    return {};
                return path;
            }
        };

        // A plugin-like analysis type exercises callbacks without knowing any view.
        auto makeAnalysis(std::function<void(prv::Provider *)> open = {}) {
            return FileBackedProviderData<std::string>({
                .typeId = AnalysisType,
                .displayName = "hex.ui.common.file"_unlocalized,
                .displayIcon = ICON_VS_FILE_CODE,
                .extensions = { { "Test Analysis", "projecttest" } },
                .encode = [](const std::string &value) { return std::vector<u8>(value.begin(), value.end()); },
                .decode = [](std::span<const u8> bytes) -> std::optional<std::string> {
                    return std::string(bytes.begin(), bytes.end());
                },
                .open = std::move(open)
            });
        }

        bool popupWithButton(ImGuiTestContext *ctx, const char *button) {
            return waitFor(ctx, [&] {
                for (int index = ctx->UiContext->OpenPopupStack.Size - 1; index >= 0; --index) {
                    auto *window = ctx->UiContext->OpenPopupStack[index].Window;
                    if (window == nullptr || !window->Active)
                        continue;
                    ctx->SetRef(window);
                    if (ctx->ItemExists(button))
                        return true;
                }
                return false;
            });
        }

        bool treeRef(ImGuiTestContext *ctx) {
            ctx->SetRef("SideBarWindow");
            const auto tree = ctx->WindowInfo("##Content/##ProjectTree");
            if (tree.Window == nullptr)
                return false;
            ctx->SetRef(tree.Window);
            return !ctx->IsError();
        }

        bool openSidebar(ImGuiTestContext *ctx) {
            if (!idle(ctx))
                return false;
            ctx->SetRef("ImHexDockSpace");
            const auto *existing = ImGui::FindWindowByName("SideBarWindow");
            if (existing != nullptr && existing->Active) {
                ctx->ItemClick("SideBarWindows/**/" ICON_VS_NOTEBOOK);
                ctx->Yield(2);
            }
            ctx->KeyDown(ImGuiMod_Shift);
            ctx->ItemClick("SideBarWindows/**/" ICON_VS_NOTEBOOK);
            ctx->KeyUp(ImGuiMod_Shift);
            ctx->Yield(3);
            if (!treeRef(ctx))
                return false;
            ctx->ItemOpen("##Project");
            ctx->ItemOpen("##ProjectFiles");
            return !ctx->IsError();
        }

        std::string fileItem(const char *name, const char *icon = ICON_VS_FILE) {
            return fmt::format("**/{}  {}", icon, name);
        }

        ImGuiID sourceItem(ImGuiTestContext *ctx, prv::Provider *provider) {
            // Source rows use a pointer scope and a formatted display label.
            // Address the stable widget ID rather than wildcard-matching its label.
            return ImHashStr("##Provider", 0, ImHashData(&provider, sizeof(provider), ctx->GetID("##Project")));
        }

        bool sourceMenu(ImGuiTestContext *ctx, const char *action) {
            if (!treeRef(ctx))
                return false;
            ctx->ItemClick(sourceItem(ctx, ImHexApi::Provider::get()), ImGuiMouseButton_Right);
            if (!popupWithButton(ctx, action))
                return false;
            ctx->ItemClick(action);
            return !ctx->IsError();
        }

        void editBinary(ImGuiTestContext *ctx) {
            ctx->SetRef("###hex.builtin.view.hex_editor.name");
            ctx->WindowFocus("//###hex.builtin.view.hex_editor.name");
            ctx->ItemDoubleClick("**/hex-byte-2", ImGuiTestOpFlags_NoCheckHoveredId);
            ctx->KeyChars("A5");
        }

        void recentSwitch(ImGuiTestContext *ctx, const char *choice) {
            IM_CHECK(ImHexApi::Provider::getProviders().empty());
            const ProjectSession session(ctx);
            IM_CHECK(session.ready);
            const auto target = session.otherProject();
            IM_CHECK(!target.empty());
            const auto path = session.write("source.bin", std::string("\x11\x22\x33", 3), true);
            auto *source = openFileByInjectedDrop(ctx, path);
            IM_CHECK(source != nullptr);
            editBinary(ctx);
            IM_CHECK(source->isDataDirty());
            const recent::RecentEntry entry {
                .displayName = "other-project", .type = "project", .entryFilePath = {},
                .data = { { "path", target.string() } }
            };
            TaskManager::doLater([entry] { recent::loadRecentEntry(entry); });
            IM_CHECK(popupWithButton(ctx, "hex.ui.common.cancel"_lang));
            IM_CHECK(ProjectManager::getPath() == session.root);
            IM_CHECK(readFile(path) == std::string("\x11\x22\x33", 3));
            // Repeated OS/menu requests must not stack dialogs or bypass the prompt.
            TaskManager::doLater([entry] { recent::loadRecentEntry(entry); });
            ctx->Yield(2);
            IM_CHECK(ProjectManager::getPath() == session.root);
            ctx->ItemClick(choice);
            ctx->Yield(3);
            if (std::string_view(choice) == "hex.ui.common.cancel"_lang.get()) {
                IM_CHECK(ProjectManager::getPath() == session.root);
                IM_CHECK(ImHexApi::Provider::get() == source && source->isDataDirty());
                IM_CHECK(hasBytes(*source, { 0x11, 0x22, 0xA5 }));
                IM_CHECK(readFile(path) == std::string("\x11\x22\x33", 3));
            } else {
                IM_CHECK(waitFor(ctx, [&] { return ProjectManager::getPath() == target; }));
                IM_CHECK(ImHexApi::Provider::getProviders().empty());
                const bool saved = std::string_view(choice) == "hex.builtin.popup.unsaved_changes.save_binary"_lang.get();
                IM_CHECK(readFile(path) == (saved ? std::string("\x11\x22\xA5", 3) : std::string("\x11\x22\x33", 3)));
            }
        }

    }

    IMGUI_TEST_SEQUENCE("Project", "Cancel switching to a recent project", ctx) {
        recentSwitch(ctx, "hex.ui.common.cancel"_lang);
    };

    IMGUI_TEST_SEQUENCE("Project", "Discard binary edits when switching projects", ctx) {
        recentSwitch(ctx, "hex.builtin.popup.unsaved_changes.discard_binary"_lang);
    };

    IMGUI_TEST_SEQUENCE("Project", "Save binary edits when switching projects", ctx) {
        recentSwitch(ctx, "hex.builtin.popup.unsaved_changes.save_binary"_lang);
    };

    IMGUI_TEST_SEQUENCE("Project", "Cancel closing a project preserves binary edits and saves analysis", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        auto analysis = makeAnalysis();
        const auto path = session.write("source.bin", std::string("\x11\x22\x33", 3), true);
        auto *source = openFileByInjectedDrop(ctx, path);
        IM_CHECK(source != nullptr);
        const auto backing = session.write("analysis.projecttest", "saved");
        IM_CHECK(analysis.bind(source, backing));
        analysis.set("pending analysis", source);
        editBinary(ctx);
        IM_CHECK(source->isDataDirty());
        ctx->MenuClick(fmt::format("//##MainMenuBar/{}/{}/{}", "hex.builtin.menu.file"_lang,
            "hex.builtin.menu.file.project"_lang, "hex.builtin.menu.file.project.close"_lang).c_str());
        IM_CHECK(popupWithButton(ctx, "hex.ui.common.cancel"_lang));
        IM_CHECK(readFile(backing) == "pending analysis");
        ctx->ItemClick("hex.ui.common.cancel"_lang.get());
        ctx->Yield(3);
        IM_CHECK(ProjectManager::getPath() == session.root);
        IM_CHECK(ImHexApi::Provider::get() == source && source->isDataDirty());
        IM_CHECK(analysis.get(source) == "pending analysis");
        IM_CHECK(readFile(path) == std::string("\x11\x22\x33", 3));
    };

    IMGUI_TEST_SEQUENCE("Project", "Rename delete cancel and restore project files", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        const auto path = session.write("note.bin", "keep these bytes");
        IM_CHECK(openSidebar(ctx));
        ctx->ItemClick(fileItem("note.bin").c_str());
        ctx->KeyPress(ImGuiKey_F2);
        ctx->Yield(2);
        ctx->ItemInputValue("**/##Name", "renamed.bin");
        const auto renamed = session.root / "renamed.bin";
        IM_CHECK(waitFor(ctx, [&] { return std::fs::exists(renamed); }));
        IM_CHECK(!std::fs::exists(path));
        IM_CHECK(readFile(renamed) == "keep these bytes");
        IM_CHECK(treeRef(ctx));
        ctx->ItemClick(fileItem("renamed.bin").c_str());
        ctx->KeyPress(ImGuiKey_Delete);
        IM_CHECK(popupWithButton(ctx, "hex.ui.common.no"_lang));
        ctx->ItemClick("hex.ui.common.no"_lang.get());
        ctx->Yield(2);
        IM_CHECK(std::fs::exists(renamed));
        IM_CHECK(treeRef(ctx));
        ctx->ItemClick(fileItem("renamed.bin").c_str());
        ctx->KeyPress(ImGuiKey_Delete);
        IM_CHECK(popupWithButton(ctx, "hex.ui.common.yes"_lang));
        ctx->ItemClick("hex.ui.common.yes"_lang.get());
        IM_CHECK(waitFor(ctx, [&] { return !std::fs::exists(renamed); }));
        IM_CHECK(waitFor(ctx, [&] { return ctx->UiContext->OpenPopupStack.empty(); }));
        IM_CHECK(idle(ctx));
        IM_CHECK(treeRef(ctx));
        ctx->ItemClick("##ProjectFiles", ImGuiMouseButton_Right);
        IM_CHECK(popupWithButton(ctx, "hex.builtin.sidebar.project.menu.restore_deleted"_lang));
        ctx->ItemClick("hex.builtin.sidebar.project.menu.restore_deleted"_lang.get());
        IM_CHECK(waitFor(ctx, [&] { return std::fs::exists(renamed); }));
        IM_CHECK(readFile(renamed) == "keep these bytes");
    };

    IMGUI_TEST_SEQUENCE("Project", "Copy multiple files and cut into a folder", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        session.write("first.bin", "first");
        session.write("second.bin", "second");
        std::fs::create_directory(session.root / "target");
        IM_CHECK(openSidebar(ctx));
        ctx->ItemClick(fileItem("first.bin").c_str());
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_C);
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_V);
        IM_CHECK(waitFor(ctx, [&] { return std::fs::exists(session.root / "first-copy-1.bin"); }));
        IM_CHECK(readFile(session.root / "first-copy-1.bin") == "first");
        ctx->KeyDown(ImGuiMod_Ctrl);
        ctx->ItemClick(fileItem("second.bin").c_str());
        ctx->KeyUp(ImGuiMod_Ctrl);
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_C);
        ctx->ItemClick(fileItem("target", ICON_VS_FOLDER).c_str());
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_V);
        IM_CHECK(waitFor(ctx, [&] { return std::fs::exists(session.root / "target/second.bin"); }));
        IM_CHECK(readFile(session.root / "target/first.bin") == "first");
        IM_CHECK(readFile(session.root / "target/second.bin") == "second");
        ctx->ItemClick(fileItem("first-copy-1.bin").c_str());
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_X);
        ctx->ItemClick(fileItem("target", ICON_VS_FOLDER).c_str());
        ctx->KeyPress(ImGuiMod_Ctrl | ImGuiKey_V);
        IM_CHECK(waitFor(ctx, [&] { return std::fs::exists(session.root / "target/first-copy-1.bin"); }));
        IM_CHECK(!std::fs::exists(session.root / "first-copy-1.bin"));
        IM_CHECK(readFile(session.root / "target/first-copy-1.bin") == "first");
    };

    IMGUI_TEST_SEQUENCE("Project", "Create a folder and binary from the project sidebar", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        IM_CHECK(openSidebar(ctx));
        ctx->ItemClick("##ProjectFiles", ImGuiMouseButton_Right);
        IM_CHECK(popupWithButton(ctx, "hex.builtin.sidebar.project.menu.new_folder"_lang));
        ctx->ItemClick("hex.builtin.sidebar.project.menu.new_folder"_lang.get());
        ctx->Yield(2);
        IM_CHECK(treeRef(ctx));
        ctx->ItemInputValue("**/##Name", "created");
        IM_CHECK(waitFor(ctx, [&] { return std::fs::is_directory(session.root / "created"); }));
        ctx->ItemClick(fileItem("created", ICON_VS_FOLDER).c_str(), ImGuiMouseButton_Right);
        IM_CHECK(popupWithButton(ctx, "hex.builtin.sidebar.project.menu.new_file"_lang));
        ctx->MenuClick(fmt::format("{}/{}", "hex.builtin.sidebar.project.menu.new_file"_lang,
            "hex.builtin.sidebar.project.menu.binary_file"_lang).c_str());
        ctx->Yield(2);
        IM_CHECK(treeRef(ctx));
        ctx->ItemInputValue("**/##Name", "new-data");
        IM_CHECK(waitFor(ctx, [&] { return ImHexApi::Provider::getProviders().size() == 1 && TaskManager::getRunningTaskCount() == 0; }));
        const auto *picker = dynamic_cast<prv::IProviderFilePicker *>(ImHexApi::Provider::get());
        IM_CHECK(picker != nullptr && picker->getPickedPath() == session.root / "created/new-data.bin");
        IM_CHECK(readFile(picker->getPickedPath()) == std::string(1, '\0'));
    };

    IMGUI_TEST_SEQUENCE("Project", "Close and reopen a source from the sidebar", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        const auto path = session.write("source.bin", "bytes", true);
        auto *source = openFileByInjectedDrop(ctx, path);
        IM_CHECK(source != nullptr);
        const auto id = source->getID();
        IM_CHECK(openSidebar(ctx));
        IM_CHECK(sourceMenu(ctx, "hex.ui.common.close"_lang));
        IM_CHECK(waitFor(ctx, [] { return ImHexApi::Provider::getProviders().empty(); }));
        IM_CHECK(treeRef(ctx));
        const auto closedItem = ImHashStr("##ClosedProvider", 0, ImHashData(&id, sizeof(id), ctx->GetID("##Project")));
        IM_CHECK(ctx->ItemExists(closedItem));
        ctx->ItemDoubleClick(closedItem);
        IM_CHECK(waitFor(ctx, [id] {
            return ImHexApi::Provider::get() != nullptr && ImHexApi::Provider::get()->getID() == id &&
                TaskManager::getRunningTaskCount() == 0;
        }));
        IM_CHECK(ImHexApi::Provider::getProviders().size() == 1);
        IM_CHECK(readFile(path) == "bytes");
    };

    IMGUI_TEST_SEQUENCE("Project", "Remove and readd membership without clearing analysis", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        auto analysis = makeAnalysis();
        const auto path = session.write("source.bin", "bytes", true);
        auto *source = openFileByInjectedDrop(ctx, path);
        IM_CHECK(source != nullptr);
        const auto backing = session.write("linked.projecttest", "analysis", true);
        IM_CHECK(analysis.bind(source, backing));
        IM_CHECK(ProjectManager::store());
        IM_CHECK(openSidebar(ctx));
        IM_CHECK(sourceMenu(ctx, "hex.builtin.sidebar.project.menu.remove_from_project"_lang));
        IM_CHECK(waitFor(ctx, [source] { return !project::impl::state().projectProviderIds.contains(source->getID()); }));
        IM_CHECK(ImHexApi::Provider::get() == source);
        IM_CHECK(analysis.get(source) == "analysis" && analysis.getBinding(source) == backing);
        IM_CHECK(sourceMenu(ctx, "hex.builtin.sidebar.project.menu.add_to_project"_lang));
        IM_CHECK(ProjectManager::store());
        const auto settings = nlohmann::json::parse(readFile(session.root / ".imhex/project.json"));
        IM_CHECK(settings["associations"][std::to_string(source->getID())].contains(AnalysisType));
        IM_CHECK(analysis.get(source) == "analysis" && readFile(path) == "bytes");
    };

    IMGUI_TEST_SEQUENCE("Project", "Removed source stays out of the reopened project", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        const auto keptPath = session.write("kept.bin", "kept bytes", true);
        const auto removedPath = session.write("removed.bin", "removed bytes", true);
        IM_CHECK(!keptPath.empty() && !removedPath.empty());
        IM_CHECK(openFileByInjectedDrop(ctx, keptPath) != nullptr);
        auto *removed = openFileByInjectedDrop(ctx, removedPath);
        IM_CHECK(removed != nullptr);

        // Removing membership leaves the source open until the project closes.
        IM_CHECK(openSidebar(ctx));
        IM_CHECK(project::impl::state().projectProviderIds.contains(removed->getID()));
        IM_CHECK(sourceMenu(ctx, "hex.builtin.sidebar.project.menu.remove_from_project"_lang));
        IM_CHECK(waitFor(ctx, [removed] { return !project::impl::state().projectProviderIds.contains(removed->getID()); }));
        IM_CHECK(ImHexApi::Provider::get() == removed);
        IM_CHECK(idle(ctx));
        ctx->MenuClick(fmt::format("//##MainMenuBar/{}/{}/{}", "hex.builtin.menu.file"_lang,
            "hex.builtin.menu.file.project"_lang, "hex.builtin.menu.file.project.close"_lang).c_str());
        IM_CHECK(waitFor(ctx, [] { return ProjectManager::isTemporaryProject() && ImHexApi::Provider::getProviders().empty(); }));

        // Reopen without a native picker and check both membership and the untouched file.
        IM_CHECK(ProjectManager::load(session.root));
        IM_CHECK(idle(ctx));
        IM_CHECK(ImHexApi::Provider::getProviders().size() == 1);
        auto *restored = ImHexApi::Provider::get();
        const auto *file = dynamic_cast<prv::IProviderFilePicker *>(restored);
        IM_CHECK(file != nullptr && file->getPickedPath() == keptPath);
        IM_CHECK(hasBytes(*restored, { 'k', 'e', 'p', 't', ' ', 'b', 'y', 't', 'e', 's' }));
        IM_CHECK(readFile(removedPath) == "removed bytes");
    };

    IMGUI_TEST_SEQUENCE("Project", "Apply analysis requires confirmation and invokes its owner", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        u32 opened = 0;
        auto analysis = makeAnalysis([&](prv::Provider *) { opened += 1; });
        auto *source = openFileByInjectedDrop(ctx, session.write("source.bin", "bytes", true));
        IM_CHECK(source != nullptr);
        const auto original = session.write("original.projecttest", "original");
        const auto replacement = session.write("replacement.projecttest", "replacement");
        IM_CHECK(analysis.bind(source, original));
        IM_CHECK(ProjectManager::store());
        IM_CHECK(openSidebar(ctx));
        for (const bool accept : { false, true }) {
            IM_CHECK(treeRef(ctx));
            ctx->ItemClick(fileItem("replacement.projecttest", ICON_VS_FILE_CODE).c_str(), ImGuiMouseButton_Right);
            IM_CHECK(popupWithButton(ctx, "hex.builtin.sidebar.project.menu.apply_to"_lang));
            ctx->MouseMove("hex.builtin.sidebar.project.menu.apply_to"_lang.get());
            const auto sourceChoice = fmt::format("**/{}", source->getName());
            IM_CHECK(popupWithButton(ctx, sourceChoice.c_str()));
            ctx->ItemClick(sourceChoice.c_str());
            IM_CHECK(popupWithButton(ctx, "hex.ui.common.yes"_lang));
            ctx->ItemClick(accept ? "hex.ui.common.yes"_lang.get() : "hex.ui.common.no"_lang.get());
            ctx->Yield(3);
            IM_CHECK(analysis.getBinding(source) == (accept ? replacement : original));
            IM_CHECK(analysis.get(source) == (accept ? "replacement" : "original"));
            IM_CHECK(opened == (accept ? 1U : 0U));
            IM_CHECK(readFile(original) == "original");
        }
    };

    IMGUI_TEST_SEQUENCE("Project", "Detach analysis keeps working content and creates a copy on edit", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        auto analysis = makeAnalysis();
        auto *source = openFileByInjectedDrop(ctx, session.write("source.bin", "bytes", true));
        IM_CHECK(source != nullptr);
        const auto original = session.write("original.projecttest", "original", true);
        IM_CHECK(analysis.bind(source, original));
        IM_CHECK(ProjectManager::store());
        IM_CHECK(openSidebar(ctx));
        ctx->NavMoveTo(sourceItem(ctx, source));
        ctx->KeyPress(ImGuiKey_RightArrow);
        const auto linkedItem = fileItem("original.projecttest", ICON_VS_FILE_CODE);
        ctx->ItemClick(linkedItem.c_str(), ImGuiMouseButton_Right);
        IM_CHECK(popupWithButton(ctx, "hex.builtin.sidebar.project.menu.remove_from_provider"_lang));
        ctx->ItemClick("hex.builtin.sidebar.project.menu.remove_from_provider"_lang.get());
        IM_CHECK(waitFor(ctx, [&] { return !analysis.isBound(source); }));
        IM_CHECK(analysis.get(source) == "original");
        IM_CHECK(ProjectManager::store());
        IM_CHECK(!analysis.isBound(source));
        analysis.set("edited", source);
        IM_CHECK(ProjectManager::store());
        const auto binding = analysis.getBinding(source);
        IM_CHECK(binding.has_value() && binding->parent_path() == session.root / "analysis");
        IM_CHECK(readFile(*binding) == "edited" && readFile(original) == "original");
    };

    IMGUI_TEST_SEQUENCE("Project", "Copy linked source and analysis into the project", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        auto analysis = makeAnalysis();
        const auto original = session.write("source.bin", "binary contents", true);
        auto *source = openFileByInjectedDrop(ctx, original);
        IM_CHECK(source != nullptr);
        const auto backing = session.write("linked.projecttest", "analysis contents", true);
        IM_CHECK(analysis.bind(source, backing));
        IM_CHECK(ProjectManager::store());
        IM_CHECK(openSidebar(ctx));
        IM_CHECK(sourceMenu(ctx, "hex.builtin.sidebar.project.menu.copy_into_project"_lang));
        const auto *picker = dynamic_cast<prv::IProviderFilePicker *>(source);
        IM_CHECK(waitFor(ctx, [&] { return picker->getPickedPath() == session.root / "sources/source.bin" && TaskManager::getRunningTaskCount() == 0; }));
        IM_CHECK(readFile(original) == "binary contents");
        IM_CHECK(treeRef(ctx));
        ctx->NavMoveTo(sourceItem(ctx, source));
        ctx->KeyPress(ImGuiKey_RightArrow);
        const auto linkedItem = fileItem("linked.projecttest", ICON_VS_FILE_CODE);
        ctx->ItemClick(linkedItem.c_str(), ImGuiMouseButton_Right);
        IM_CHECK(popupWithButton(ctx, "hex.builtin.sidebar.project.menu.copy_into_project"_lang));
        ctx->ItemClick("hex.builtin.sidebar.project.menu.copy_into_project"_lang.get());
        IM_CHECK(waitFor(ctx, [&] { return analysis.getBinding(source) == session.root / "analysis/linked.projecttest"; }));
        IM_CHECK(analysis.get(source) == "analysis contents");
        IM_CHECK(readFile(backing) == "analysis contents");
        IM_CHECK(readFile(session.root / "sources/source.bin") == "binary contents");
    };

    IMGUI_TEST_SEQUENCE("Project", "Retry failed analysis save from the sidebar", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        auto analysis = makeAnalysis();
        auto *source = openFileByInjectedDrop(ctx, session.write("source.bin", "bytes", true));
        IM_CHECK(source != nullptr);
        const auto backing = session.write("analysis.projecttest", "saved");
        IM_CHECK(analysis.bind(source, backing));
        IM_CHECK(ProjectManager::store());
        IM_CHECK(openSidebar(ctx));
        const auto filesPosition = ctx->ItemInfo("##ProjectFiles").RectFull.Min.y;
        analysis.set("pending", source);
        std::fs::rename(backing, session.root / "old.projecttest");
        std::fs::create_directory(backing);
        IM_CHECK(!ProjectManager::store());
        ctx->Yield(2);
        IM_CHECK(treeRef(ctx));
        IM_CHECK(ctx->ItemInfo("##ProjectFiles").RectFull.Min.y == filesPosition);
        IM_CHECK(analysis.get(source) == "pending");
        std::fs::remove(backing);
        ctx->ItemClick("##Project", ImGuiMouseButton_Right);
        IM_CHECK(popupWithButton(ctx, "hex.builtin.sidebar.project.retry"_lang));
        ctx->ItemClick("hex.builtin.sidebar.project.retry"_lang.get());
        IM_CHECK(waitFor(ctx, [&] { return readFile(backing) == "pending" && !analysis.hasPendingData(source); }));
        IM_CHECK(ImHexApi::Provider::get() == source);
        IM_CHECK(analysis.getPersistenceState(source) == FileBackedProviderDataBase::PersistenceState::Saved);
        IM_CHECK(treeRef(ctx));
        IM_CHECK(ctx->ItemInfo("##ProjectFiles").RectFull.Min.y == filesPosition);
    };

    IMGUI_TEST_SEQUENCE("Project", "Opening associated analysis selects its source and delegates to its owner", ctx) {
        IM_CHECK(ImHexApi::Provider::getProviders().empty());
        const ProjectSession session(ctx);
        IM_CHECK(session.ready);
        u32 opened = 0;
        prv::Provider *openedFor = nullptr;
        auto analysis = makeAnalysis([&](prv::Provider *provider) { opened += 1; openedFor = provider; });
        auto *first = openFileByInjectedDrop(ctx, session.write("one.bin", "one", true));
        IM_CHECK(first != nullptr);
        const auto backing = session.write("owned.projecttest", "first analysis");
        IM_CHECK(analysis.bind(first, backing));
        auto *second = openFileByInjectedDrop(ctx, session.write("two.bin", "two", true));
        IM_CHECK(second != nullptr && ImHexApi::Provider::get() == second);
        analysis.set("second analysis", second);
        IM_CHECK(openSidebar(ctx));
        ctx->ItemDoubleClick(("##ProjectFiles/" + fileItem("owned.projecttest", ICON_VS_FILE_CODE)).c_str());
        ctx->Yield(3);
        IM_CHECK(opened == 1 && openedFor == first);
        IM_CHECK(ImHexApi::Provider::get() == first);
        IM_CHECK(analysis.get(second) == "second analysis");
        IM_CHECK(analysis.get(first) == "first analysis");
        IM_CHECK(readFile(backing) == "first analysis");
    };

}
