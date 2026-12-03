#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace usl {
    enum class UpdateState {
        Idle,
        Checking,
        UpToDate,
        Available,
        Downloading,
        ReadyToRestart,
        Incompatible,
        Error,
    };

    struct UpdateInfo {
        UpdateState state = UpdateState::Idle;
        std::string currentVersion;
        std::string latestVersion;
        std::string downloadUrl;
        std::string releaseUrl;
        std::string sha256Hex;
        std::string notes;
        std::string statusText;
        int progressPercent = 0;
        bool compatible = true;
    };

    class Updater {
    public:
        using Listener = std::function<void(UpdateInfo const&)>;

        static Updater& get();

        UpdateInfo const& info() const { return m_info; }

        void checkForUpdates(bool userInitiated);
        void downloadAndInstall(bool userInitiated);
        void skipCurrentVersion();
        void restartGame();

        bool shouldShowMenuPrompt() const { return m_menuPromptPending; }
        void markMenuPromptShown() { m_menuPromptPending = false; }

        uint64_t addListener(Listener cb);
        void removeListener(uint64_t id);

    private:
        Updater();
        void notify();
        void setStatus(UpdateState state, std::string text);
        bool isTagSkipped(std::string const& tag) const;
        std::string currentCompatKey(std::string const& tag) const;

        UpdateInfo m_info;
        bool m_menuPromptPending = false;
        bool m_activeCheck = false;
        bool m_activeDownload = false;
        uint64_t m_nextListenerId = 1;
        std::unordered_map<uint64_t, Listener> m_listeners;
    };
}
