#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/ui/Notification.hpp>
#include "../Updater.hpp"

using namespace geode::prelude;

class $modify(USLMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

        WeakRef<MenuLayer> self = this;
        queueInMainThread([self]() {
            if (!self.lock()) return;
            if (PlayLayer::get() || LevelEditorLayer::get()) return;

            auto& updater = usl::Updater::get();
            if (!updater.shouldShowMenuPrompt()) return;

            auto info = updater.info();
            if (info.state == usl::UpdateState::ReadyToRestart) {
                updater.markMenuPromptShown();
                createQuickPopup(
                    "USL Integration",
                    fmt::format(
                        "USL Integration <cg>{}</c> is downloaded and ready.\nRestart Geometry Dash now to apply it?",
                        info.latestVersion
                    ),
                    "Later",
                    "Restart",
                    [](auto, bool restart) {
                        if (restart) usl::Updater::get().restartGame();
                    }
                );
            } else if (info.state == usl::UpdateState::Available) {
                updater.markMenuPromptShown();
                Notification::create(
                    fmt::format("USL Integration {} available — check USL Hub", info.latestVersion),
                    NotificationIcon::Info,
                    4.5f
                )->show();
            }
        });

        return true;
    }
};
