#include "Updater.hpp"
#include "UpdaterLogic.hpp"
#include "USL.hpp"

#include <Geode/Geode.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/loader/Dirs.hpp>
#include <Geode/loader/ModMetadata.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/crypto.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/general.hpp>
#include <Geode/utils/web.hpp>
#include <asp/fs/fs.hpp>
#include <asp/time/Duration.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>

using namespace geode::prelude;

namespace usl {
    namespace {
        constexpr std::string_view SAVED_SKIPPED_KEY = "updater-skipped-version";
        constexpr std::string_view SAVED_INCOMPAT_KEY = "updater-incompatible-key";

        bool inGameplayOrEditor() {
            return PlayLayer::get() != nullptr || LevelEditorLayer::get() != nullptr;
        }

        struct ReleaseProbe {
            bool ok = false;
            int httpCode = 0;
            std::string tag;
            std::string downloadUrl;
            std::string releaseUrl;
            std::string sha256Hex;
            std::string notes;
            std::string error;
        };

        ReleaseProbe parseGitHubApiRelease(matjson::Value const& root) {
            ReleaseProbe out;
            if (!root.isObject() || !root.contains("tag_name")) {
                out.error = "Invalid GitHub release payload.";
                return out;
            }
            if (root.contains("draft") && root["draft"].asBool().unwrapOr(false)) {
                out.error = "Latest release is marked as draft.";
                return out;
            }
            out.tag = root["tag_name"].asString().unwrapOrDefault();
            if (out.tag.empty()) {
                out.error = "GitHub release is missing tag_name.";
                return out;
            }

            out.releaseUrl = root.contains("html_url")
                ? root["html_url"].asString().unwrapOrDefault()
                : updater::releasePageUrl(out.tag);
            if (!updater::isAllowedHttpsUrl(out.releaseUrl)) {
                out.releaseUrl = updater::releasePageUrl(out.tag);
            }

            if (root.contains("body") && root["body"].isString()) {
                out.notes = updater::formatReleaseNotes(root["body"].asString().unwrapOrDefault());
            }

            if (root.contains("assets") && root["assets"].isArray()) {
                for (auto const& asset : root["assets"].asArray().unwrap()) {
                    if (!asset.isObject()) continue;
                    auto name = asset["name"].asString().unwrapOrDefault();
                    if (name == updater::ASSET_NAME) {
                        auto dl = asset["browser_download_url"].asString().unwrapOrDefault();
                        if (updater::isAllowedHttpsUrl(dl)) {
                            out.downloadUrl = std::move(dl);
                        }
                        if (asset.contains("digest") && asset["digest"].isString()) {
                            if (auto parsed = updater::parseSha256Digest(asset["digest"].asString().unwrapOrDefault())) {
                                out.sha256Hex = std::move(*parsed);
                            }
                        }
                        break;
                    }
                }
            }

            if (out.downloadUrl.empty()) {
                out.error = fmt::format("Release {} does not contain {}.", out.tag, updater::ASSET_NAME);
                return out;
            }
            out.ok = true;
            return out;
        }

        arc::Future<ReleaseProbe> fetchLatestRelease(std::string userAgent) {
            ReleaseProbe probe;
            auto req = web::WebRequest()
                .userAgent(userAgent)
                .header("Accept", "application/vnd.github+json")
                .timeout(asp::Duration::fromSecs(15));
            auto res = co_await req.get(std::string(updater::API_LATEST_URL));
            probe.httpCode = res.code();

            if (res.ok()) {
                if (auto json = res.json(); json.isOk()) {
                    co_return parseGitHubApiRelease(json.unwrap());
                }
                probe.error = "GitHub API returned invalid JSON.";
                co_return probe;
            }

            // Fall back to the web redirect when GitHub API rate-limits unauthenticated requests.
            if (res.code() == 403 || res.code() == 429) {
                auto webReq = web::WebRequest()
                    .userAgent(std::move(userAgent))
                    .followRedirects(false)
                    .timeout(asp::Duration::fromSecs(15));
                auto webRes = co_await webReq.get(std::string(updater::WEB_LATEST_URL));
                if (auto loc = webRes.header("location")) {
                    if (auto tag = updater::parseTagFromLocation(*loc)) {
                        probe.ok = true;
                        probe.tag = std::move(*tag);
                        probe.downloadUrl = updater::releaseDownloadUrl(probe.tag);
                        probe.releaseUrl = updater::releasePageUrl(probe.tag);
                        co_return probe;
                    }
                }
            }

            probe.error = res.code() > 0
                ? fmt::format("Update check failed (HTTP {}).", res.code())
                : "Could not reach GitHub Releases.";
            co_return probe;
        }

        struct DownloadOutcome {
            bool ok = false;
            bool incompatible = false;
            std::string error;
        };

        arc::Future<DownloadOutcome> performDownloadAndStage(
            std::string url,
            std::string userAgent,
            std::string expectedSha256,
            std::string expectedId,
            VersionInfo currentVersion,
            asp::fs::Path tempDir,
            asp::fs::Path packagePath,
            std::function<void(int)> onProgress
        ) {
            DownloadOutcome out;
            if (!updater::isAllowedHttpsUrl(url)) {
                out.error = "Blocked untrusted download URL.";
                co_return out;
            }

            auto lastReported = std::make_shared<std::atomic<int>>(-1);
            auto req = web::WebRequest()
                .userAgent(std::move(userAgent))
                .followRedirects(true)
                .timeout(asp::Duration::fromSecs(60))
                .onProgress([onProgress = std::move(onProgress), lastReported](web::WebProgress const& prog) {
                    if (auto dl = prog.downloadProgress()) {
                        int pct = std::clamp(static_cast<int>(std::lround(*dl * 100.f)), 0, 100);
                        int prev = lastReported->load();
                        if (pct != prev && (pct == 100 || pct - prev >= 4)) {
                            lastReported->store(pct);
                            queueInMainThread([onProgress, pct]() {
                                onProgress(pct);
                            });
                        }
                    }
                });

            auto res = co_await req.get(url);
            if (!res.ok()) {
                out.error = res.code() > 0
                    ? fmt::format("Download failed (HTTP {}).", res.code())
                    : "Download failed (network error).";
                co_return out;
            }

            auto bytes = std::move(res).data();
            if (bytes.empty()) {
                out.error = "Downloaded update archive is empty.";
                co_return out;
            }

            if (!expectedSha256.empty()) {
                auto actualHash = geode::sha256(bytes).toString();
                if (updater::asciiLower(actualHash) != expectedSha256) {
                    out.error = "Downloaded package failed SHA-256 verification.";
                    co_return out;
                }
            }

            if (auto dirRes = file::createDirectoryAll(tempDir); dirRes.isErr()) {
                out.error = "Failed to prepare temporary directory for update.";
                co_return out;
            }

            auto tmpPath = tempDir / "usl-update.geode.tmp";
            auto cleanupTmp = [&]() {
                (void)asp::fs::remove(tmpPath);
            };

            if (auto writeTmp = file::writeBinarySafe(tmpPath, bytes); writeTmp.isErr()) {
                cleanupTmp();
                out.error = fmt::format("Failed to stage update file: {}", writeTmp.unwrapErr());
                co_return out;
            }

            auto unzipRes = file::Unzip::create(tmpPath);
            if (unzipRes.isErr()) {
                cleanupTmp();
                out.error = "Downloaded file is not a valid .geode package.";
                co_return out;
            }

            auto meta = ModMetadata::createFromGeodeFile(tmpPath);
            if (meta.hasErrors()) {
                cleanupTmp();
                auto errs = meta.getErrors();
                out.error = errs.empty() ? "Invalid mod metadata in update package." : errs.front();
                co_return out;
            }

            if (meta.getID() != expectedId) {
                cleanupTmp();
                out.error = fmt::format("Unexpected mod ID in update ({}).", meta.getID());
                co_return out;
            }

            if (meta.getVersion() <= currentVersion) {
                cleanupTmp();
                out.error = "Downloaded package is not newer than the installed version.";
                co_return out;
            }

            if (auto compat = meta.checkTargetVersions(); compat.isErr()) {
                cleanupTmp();
                out.incompatible = true;
                out.error = fmt::format("Not compatible with this GD/Geode version: {}", compat.unwrapErr());
                co_return out;
            }

            auto binName = meta.getBinaryName();
            if (!binName.empty() && !unzipRes.unwrap().hasEntry(std::string_view(binName))) {
                cleanupTmp();
                out.incompatible = true;
                out.error = fmt::format("Update package has no binary for this platform ({}).", binName);
                co_return out;
            }

            cleanupTmp();

            if (auto writePkg = file::writeBinarySafe(packagePath, bytes); writePkg.isErr()) {
                out.error = fmt::format("Could not write updated mod file: {}", writePkg.unwrapErr());
                co_return out;
            }

            (void)asp::fs::remove(tempDir / "modified-at");
            out.ok = true;
            co_return out;
        }
    }

    Updater& Updater::get() {
        static Updater instance;
        return instance;
    }

    Updater::Updater() {
        m_info.currentVersion = Mod::get()->getVersion().toVString();
        m_info.releaseUrl = std::string(updater::RELEASES_PAGE_URL);
        m_info.statusText = "Click Check Now to check GitHub Releases.";
    }

    void Updater::notify() {
        auto copy = m_listeners;
        for (auto const& [id, cb] : copy) {
            if (cb) cb(m_info);
        }
    }

    void Updater::setStatus(UpdateState state, std::string text) {
        m_info.state = state;
        m_info.statusText = std::move(text);
        notify();
    }

    bool Updater::isTagSkipped(std::string const& tag) const {
        auto skipped = Mod::get()->getSavedValue<std::string>(SAVED_SKIPPED_KEY, "");
        return !skipped.empty() && skipped == tag;
    }

    std::string Updater::currentCompatKey(std::string const& tag) const {
        return updater::makeIncompatibleKey(
            tag,
            Loader::get()->getGameVersion(),
            Loader::get()->getVersion().toVString()
        );
    }

    uint64_t Updater::addListener(Listener cb) {
        uint64_t id = m_nextListenerId++;
        m_listeners.emplace(id, std::move(cb));
        return id;
    }

    void Updater::removeListener(uint64_t id) {
        m_listeners.erase(id);
    }

    void Updater::checkForUpdates(bool userInitiated) {
        if (m_activeCheck || m_activeDownload) return;
        if (m_info.state == UpdateState::ReadyToRestart) {
            if (userInitiated) {
                setStatus(UpdateState::ReadyToRestart, fmt::format(
                    "{} is installed. Restart Geometry Dash to apply it.", m_info.latestVersion
                ));
            }
            return;
        }

        m_activeCheck = true;
        m_info.currentVersion = Mod::get()->getVersion().toVString();
        setStatus(UpdateState::Checking, "Checking GitHub Releases...");

        auto ua = fmt::format("USL-Geode/{}", m_info.currentVersion);
        async::spawn(
            fetchLatestRelease(std::move(ua)),
            [this, userInitiated](ReleaseProbe probe) {
                queueInMainThread([this, userInitiated, probe = std::move(probe)]() mutable {
                    m_activeCheck = false;
                    if (!probe.ok) {
                        m_info.compatible = true;
                        if (userInitiated || m_info.state == UpdateState::Checking) {
                            setStatus(UpdateState::Error, probe.error);
                        }
                        return;
                    }

                    auto parsedLatest = VersionInfo::parse(probe.tag);
                    if (parsedLatest.isErr()) {
                        setStatus(UpdateState::Error, fmt::format("Invalid release tag '{}'.", probe.tag));
                        return;
                    }

                    auto current = Mod::get()->getVersion();
                    auto latest = parsedLatest.unwrap();
                    m_info.latestVersion = latest.toVString();
                    m_info.downloadUrl = std::move(probe.downloadUrl);
                    m_info.releaseUrl = std::move(probe.releaseUrl);
                    m_info.sha256Hex = std::move(probe.sha256Hex);
                    m_info.notes = std::move(probe.notes);

                    if (latest <= current) {
                        auto skipped = Mod::get()->getSavedValue<std::string>(SAVED_SKIPPED_KEY, "");
                        if (!skipped.empty()) {
                            if (auto sv = VersionInfo::parse(skipped); sv.isOk() && sv.unwrap() <= current) {
                                Mod::get()->setSavedValue<std::string>(SAVED_SKIPPED_KEY, "");
                            }
                        }
                        Mod::get()->setSavedValue<std::string>(SAVED_INCOMPAT_KEY, "");
                        m_info.compatible = true;
                        m_menuPromptPending = false;
                        setStatus(UpdateState::UpToDate, fmt::format(
                            "Up to date ({}).", m_info.currentVersion
                        ));
                        return;
                    }

                    auto incompatKey = currentCompatKey(m_info.latestVersion);
                    auto cachedIncompat = Mod::get()->getSavedValue<std::string>(SAVED_INCOMPAT_KEY, "");
                    if (!userInitiated && cachedIncompat == incompatKey) {
                        m_info.compatible = false;
                        m_menuPromptPending = false;
                        setStatus(UpdateState::Incompatible, fmt::format(
                            "{} requires a different GD or Geode version.", m_info.latestVersion
                        ));
                        return;
                    }

                    m_info.compatible = true;
                    if (!userInitiated && isTagSkipped(m_info.latestVersion)) {
                        m_menuPromptPending = false;
                        setStatus(UpdateState::Available, fmt::format(
                            "Update {} available (skipped).", m_info.latestVersion
                        ));
                        return;
                    }

                    if (!userInitiated && settings::autoInstallUpdates()) {
                        setStatus(UpdateState::Available, fmt::format(
                            "Update {} found. Auto-downloading...", m_info.latestVersion
                        ));
                        downloadAndInstall(false);
                        return;
                    }

                    m_menuPromptPending = true;
                    setStatus(UpdateState::Available, fmt::format(
                        "Update {} is available!", m_info.latestVersion
                    ));
                });
            }
        );
    }

    void Updater::downloadAndInstall(bool userInitiated) {
        if (m_activeDownload || m_activeCheck) return;
        if (m_info.state == UpdateState::ReadyToRestart) return;
        if (m_info.downloadUrl.empty()) {
            checkForUpdates(userInitiated);
            return;
        }

        m_activeDownload = true;
        m_info.progressPercent = 0;
        setStatus(UpdateState::Downloading, fmt::format("Downloading {} (0%)...", m_info.latestVersion));

        auto pkgPath = Mod::get()->getPackagePath();
        if (pkgPath.empty()) {
            pkgPath = dirs::getModsDir() / fmt::format("{}.geode", Mod::get()->getID());
        }

        auto ua = fmt::format("USL-Geode/{}", m_info.currentVersion);
        auto targetUrl = m_info.downloadUrl;
        auto expectedHash = m_info.sha256Hex;
        auto expectedId = std::string(Mod::get()->getID());
        auto currentVer = Mod::get()->getVersion();
        auto tempDir = Mod::get()->getTempDir();
        auto versionTag = m_info.latestVersion;

        async::spawn(
            performDownloadAndStage(
                std::move(targetUrl),
                std::move(ua),
                std::move(expectedHash),
                std::move(expectedId),
                currentVer,
                std::move(tempDir),
                std::move(pkgPath),
                [this, versionTag](int pct) {
                    if (!m_activeDownload) return;
                    m_info.progressPercent = pct;
                    setStatus(UpdateState::Downloading, fmt::format(
                        "Downloading {} ({}%)...", versionTag, pct
                    ));
                }
            ),
            [this, userInitiated](DownloadOutcome outcome) {
                queueInMainThread([this, userInitiated, outcome = std::move(outcome)]() {
                    m_activeDownload = false;
                    if (outcome.ok) {
                        Mod::get()->setSavedValue<std::string>(SAVED_SKIPPED_KEY, "");
                        Mod::get()->setSavedValue<std::string>(SAVED_INCOMPAT_KEY, "");
                        m_info.progressPercent = 100;
                        m_info.compatible = true;
                        m_menuPromptPending = true;
                        setStatus(UpdateState::ReadyToRestart, fmt::format(
                            "Updated to {}! Restart Geometry Dash to apply.", m_info.latestVersion
                        ));
                        if (!inGameplayOrEditor()) {
                            Notification::create(
                                fmt::format("USL Integration {} ready — restart to apply", m_info.latestVersion),
                                NotificationIcon::Success,
                                4.5f
                            )->show();
                        }
                        return;
                    }

                    if (outcome.incompatible) {
                        m_info.compatible = false;
                        m_menuPromptPending = false;
                        Mod::get()->setSavedValue<std::string>(
                            SAVED_INCOMPAT_KEY, currentCompatKey(m_info.latestVersion)
                        );
                        setStatus(UpdateState::Incompatible, outcome.error);
                    } else {
                        setStatus(UpdateState::Error, outcome.error);
                        if (userInitiated && !inGameplayOrEditor()) {
                            Notification::create(outcome.error, NotificationIcon::Error, 3.5f)->show();
                        }
                    }
                });
            }
        );
    }

    void Updater::skipCurrentVersion() {
        if (m_info.latestVersion.empty()) return;
        Mod::get()->setSavedValue<std::string>(SAVED_SKIPPED_KEY, m_info.latestVersion);
        m_menuPromptPending = false;
        setStatus(UpdateState::Available, fmt::format("Skipped {}.", m_info.latestVersion));
    }

    void Updater::restartGame() {
        utils::game::restart(true);
    }
}
