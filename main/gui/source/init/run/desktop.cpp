#if !defined(OS_WEB)

    #include <hex/api/events/requests_lifecycle.hpp>
    #include <hex/api/imhex_api/system.hpp>
    #include <wolv/utils/guards.hpp>

    #include <init/run.hpp>
    #include <init/ui_tests.hpp>
    #include <window.hpp>

    #include <GLFW/glfw3.h>

    namespace hex::init {

        int runImHex() {
            glfwWindowHintString(GLFW_WAYLAND_APP_ID, "net.werwolv.ImHex");
            glfwWindowHintString(GLFW_X11_CLASS_NAME, "net.werwolv.ImHex");
            // Initialize GLFW
            if (!glfwInit()) {
                log::fatal("Failed to initialize GLFW!");
                std::abort();
            }
            ON_SCOPE_EXIT { glfwTerminate(); };

            bool shouldRestart = false;
            int exitCode = EXIT_SUCCESS;
            do {
                // Register an event handler that will make ImHex restart when requested
                shouldRestart = false;
                RequestRestartImHex::subscribe([&] {
                    shouldRestart = true;
                });

                // Splash window
                {
                    auto splashWindow = initializeImHex();
                    // Draw the splash window while tasks are running

                    while (true) {
                        const auto result = splashWindow->loop();
                        if (result.has_value()) {
                            if (!result.value()) {
                                ImHexApi::System::impl::addInitArgument("tasks-failed");
                            }

                            break;
                        }
                    }

                    handleFileOpenRequest();
                }

                // Main window
                {
                    UiTestRunner uiTests;
                    Window window;
                    initializationFinished();

                    window.loop();
                    if (uiTestsEnabled())
                        exitCode = uiTests.result();
                }

                deinitializeImHex();
            } while (shouldRestart);

            return exitCode;
        }

    }

#endif
