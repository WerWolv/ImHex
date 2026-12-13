#pragma once

#include <filesystem>
#include <functional>

namespace hex::plugin::builtin {

    void openProject();
    void openProject(const std::filesystem::path &path);
    void openFolder();
    void createProject();
    void closeProject();
    void confirmProjectTransition(std::function<void()> continuation);
    bool saveProviderData();
    bool saveProject();
    bool saveProjectAs();

}
