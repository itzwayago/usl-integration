#include "UpdatePopup.hpp"
#include "../UI.hpp"
#include <Geode/utils/web.hpp>
#include <algorithm>

using namespace geode::prelude;

namespace {
    constexpr float W = 360.f;
    constexpr float H = 220.f;

    ccColor3B statusColor(usl::UpdateState state) {
        switch (state) {
            case usl::UpdateState::UpToDate:
            case usl::UpdateState::ReadyToRestart:
                return { 110, 235, 110 };
            case usl::UpdateState::Available:
            case usl::UpdateState::Downloading:
                return { 255, 220, 90 };
            case usl::UpdateState::Incompatible:
            case usl::UpdateState::Error:
                return { 255, 115, 115 };
            case usl::UpdateState::Idle:
            case usl::UpdateState::Checking:
                return { 215, 225, 255 };
        }
        return { 255, 255, 255 };
    }
}

USLUpdatePopup* USLUpdatePopup::create() {
    auto ret = new USLUpdatePopup();
    if (ret->init()) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}

USLUpdatePopup::~USLUpdatePopup() {
    if (m_listenerId != 0) {
        usl::Updater::get().removeListener(m_listenerId);
        m_listenerId = 0;
    }
}

void USLUpdatePopup::onExit() {
    if (m_listenerId != 0) {
        usl::Updater::get().removeListener(m_listenerId);
        m_listenerId = 0;
    }
    Popup::onExit();
}

bool USLUpdatePopup::init() {
    if (!Popup::init(W, H)) return false;
    setTitle("USL Integration Updates");

    m_versionsLabel = usl::ui::label("", "goldFont.fnt", 0.52f);
    m_versionsLabel->setPosition({ W / 2.f, H - 52.f });
    m_mainLayer->addChild(m_versionsLabel);

    m_statusLabel = usl::ui::label("", "bigFont.fnt", 0.34f);
    m_statusLabel->setPosition({ W / 2.f, H - 72.f });
    m_mainLayer->addChild(m_statusLabel);

    auto notesBox = usl::ui::panel({ 320.f, 84.f }, { 0, 0, 0 }, 90);
    notesBox->setPosition({ W / 2.f, 96.f });
    m_mainLayer->addChild(notesBox);

    m_notesLabel = geode::Label::create("", "chatFont.fnt");
    m_notesLabel->setAlignment(geode::Label::Alignment::Center);
    m_notesLabel->setMaxWidth(300.f);
    m_notesLabel->setScale(0.72f);
    m_notesLabel->setPosition({ W / 2.f, 96.f });
    m_mainLayer->addChild(m_notesLabel, 2);

    m_actionsMenu = CCMenu::create();
    m_actionsMenu->setID("update-actions-menu"_spr);
    m_actionsMenu->ignoreAnchorPointForPosition(false);
    m_actionsMenu->setContentSize({ 324.f, 36.f });
    m_actionsMenu->setPosition({ W / 2.f, 30.f });
    m_actionsMenu->setLayout(RowLayout::create()->setGap(10.f)->setAutoScale(false));
    m_mainLayer->addChild(m_actionsMenu, 2);

    WeakRef<USLUpdatePopup> self = this;
    m_listenerId = usl::Updater::get().addListener([self](usl::UpdateInfo const& info) {
        if (auto popup = self.lock()) {
            popup->refresh(info);
        }
    });

    auto const& currentInfo = usl::Updater::get().info();
    refresh(currentInfo);
    if (currentInfo.state == usl::UpdateState::Idle) {
        usl::Updater::get().checkForUpdates(true);
    }
    return true;
}

void USLUpdatePopup::refresh(usl::UpdateInfo const& info) {
    if (m_versionsLabel) {
        std::string verLine = info.latestVersion.empty()
            ? fmt::format("Installed: {}", info.currentVersion)
            : fmt::format("Installed: {}   Latest: {}", info.currentVersion, info.latestVersion);
        m_versionsLabel->setString(verLine.c_str());
        m_versionsLabel->limitLabelWidth(W - 40.f, 0.52f, 0.25f);
    }

    if (m_statusLabel) {
        m_statusLabel->setString(info.statusText.c_str());
        m_statusLabel->setColor(statusColor(info.state));
        m_statusLabel->limitLabelWidth(W - 40.f, 0.34f, 0.18f);
    }

    if (m_notesLabel) {
        std::string notes = info.notes;
        if (notes.empty()) {
            switch (info.state) {
                case usl::UpdateState::Checking:
                    notes = "Contacting GitHub Releases for itzwayago/usl-integration...";
                    break;
                case usl::UpdateState::Downloading:
                    notes = fmt::format("Downloading package... {}%", info.progressPercent);
                    break;
                case usl::UpdateState::UpToDate:
                    notes = "You have the latest release of USL Integration installed.";
                    break;
                case usl::UpdateState::ReadyToRestart:
                    notes = "Package verified and staged cleanly. Restart Geometry Dash to load the new version.";
                    break;
                case usl::UpdateState::Incompatible:
                    notes = "This release targets a newer Geometry Dash or Geode version. Update the game/loader first.";
                    break;
                default:
                    notes = "Release notes are available on GitHub.";
                    break;
            }
        }
        m_notesLabel->setText(std::move(notes));
        m_notesLabel->setLimitLabelSize({ 300.f, 74.f }, 0.72f, 0.35f);
    }

    WeakRef<USLUpdatePopup> self = this;
    auto infoCopy = info;
    queueInMainThread([self, infoCopy = std::move(infoCopy)]() {
        if (auto popup = self.lock()) {
            popup->rebuildButtons(infoCopy);
        }
    });
}

void USLUpdatePopup::rebuildButtons(usl::UpdateInfo const& info) {
    if (!m_actionsMenu) return;
    m_actionsMenu->removeAllChildrenWithCleanup(true);

    auto addBtn = [&](char const* caption, char const* tex, float width, char const* id, std::function<void()> cb) {
        auto spr = ButtonSprite::create(caption, static_cast<int>(width), true, "goldFont.fnt", tex, 28.f, 0.58f);
        if (spr->m_label) spr->m_label->limitLabelWidth(width - 14.f, 0.58f, 0.22f);
        auto item = CCMenuItemExt::createSpriteExtra(spr, [cb = std::move(cb)](auto) { cb(); });
        item->setID(id);
        m_actionsMenu->addChild(item);
    };

    switch (info.state) {
        case usl::UpdateState::Checking:
        case usl::UpdateState::Downloading:
            break;
        case usl::UpdateState::Available:
            addBtn("Update Now", "GJ_button_01.png", 104.f, "download-update-button", [] {
                usl::Updater::get().downloadAndInstall(true);
            });
            addBtn("Skip", "GJ_button_04.png", 70.f, "skip-update-button", [] {
                usl::Updater::get().skipCurrentVersion();
            });
            break;
        case usl::UpdateState::ReadyToRestart:
            addBtn("Restart Game", "GJ_button_01.png", 122.f, "restart-game-button", [] {
                usl::Updater::get().restartGame();
            });
            break;
        case usl::UpdateState::Idle:
        case usl::UpdateState::UpToDate:
        case usl::UpdateState::Incompatible:
        case usl::UpdateState::Error:
            addBtn("Check Now", "GJ_button_01.png", 104.f, "check-updates-button", [] {
                usl::Updater::get().checkForUpdates(true);
            });
            break;
    }

    addBtn("GitHub", "GJ_button_02.png", 80.f, "github-releases-button", [url = info.releaseUrl] {
        web::openLinkInBrowser(url.empty() ? "https://github.com/itzwayago/usl-integration/releases" : url);
    });
    m_actionsMenu->updateLayout();
}
