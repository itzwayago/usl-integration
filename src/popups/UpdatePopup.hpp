#pragma once

#include "../Updater.hpp"
#include <Geode/ui/Label.hpp>
#include <Geode/ui/Popup.hpp>
#include <cstdint>

class USLUpdatePopup : public geode::Popup {
public:
    static USLUpdatePopup* create();
    ~USLUpdatePopup() override;

    void onExit() override;

protected:
    bool init() override;
    void refresh(usl::UpdateInfo const& info);
    void rebuildButtons(usl::UpdateInfo const& info);

    cocos2d::CCLabelBMFont* m_versionsLabel = nullptr;
    cocos2d::CCLabelBMFont* m_statusLabel = nullptr;
    geode::Label* m_notesLabel = nullptr;
    cocos2d::CCMenu* m_actionsMenu = nullptr;
    uint64_t m_listenerId = 0;
};
