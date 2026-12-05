#pragma once

#include <hex.hpp>
#include <imgui.h>

#include <list>
#include <memory>
#include <mutex>
#include <hex/api/task_manager.hpp>

namespace hex {

    namespace impl {

        class ToastBase {
        public:
            ToastBase(ImColor color, bool persistent = false) : m_color(color), m_persistent(persistent) {}
            virtual ~ToastBase() = default;

            virtual void draw() { drawContent(); }
            virtual void drawContent() = 0;

            [[nodiscard]] static std::list<std::unique_ptr<ToastBase>> &getQueuedToasts();

            [[nodiscard]] const ImColor& getColor() const {
                return m_color;
            }

            void setAppearTime(double appearTime) {
                m_appearTime = appearTime;
            }

            [[nodiscard]] double getAppearTime() const {
                return m_appearTime;
            }

            [[nodiscard]] bool isPersistent() const {
                return m_persistent;
            }

            void close() {
                m_closed = true;
            }

            [[nodiscard]] bool shouldClose() const {
                return m_closed;
            }

            constexpr static double VisibilityTime = 4.0;

        protected:
            static std::mutex& getMutex();

            double m_appearTime = 0;
            ImColor m_color;
            bool m_persistent;
            bool m_closed = false;
        };

    }

    template<typename T>
    class Toast : public impl::ToastBase {
    public:
        using impl::ToastBase::ToastBase;

        template<typename ...Args>
        static void open(Args && ... args) {
            TaskManager::doLater([=] {
                auto toast = std::make_unique<T>(args...);
                getQueuedToasts().emplace_back(std::move(toast));
            });
        }
    };

}
