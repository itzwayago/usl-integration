#include "ListPopup.hpp"
#include "../UI.hpp"

using namespace geode::prelude;

bool USLListPopup::initList(usl::ListType type, std::string const& title, CCSize size) {
    if (!Popup::init(size.width, size.height)) return false;
    setTitle(title.c_str(), "goldFont.fnt", 0.75f, 18.f);

    auto listSize = CCSize { size.width - 30.f, size.height - 86.f };
    auto frame = usl::ui::panel(listSize + CCSize { 6.f, 6.f }, { 0, 0, 0 }, 90);
    frame->setPosition({ size.width / 2.f, 20.f + listSize.height / 2.f });
    frame->setID("list-frame"_spr);
    m_mainLayer->addChild(frame);

    m_scroll = ScrollLayer::create(listSize);
    m_scroll->setPosition(frame->getPosition());
    m_scroll->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout(2.f));
    m_scroll->setID("list"_spr);
    m_mainLayer->addChild(m_scroll, 2);

    float switcherW = std::min(260.f, m_size.width - 60.f);
    constexpr float switcherH = 24.f;
    auto switcher = CCNode::create();
    switcher->setID("list-switcher"_spr);
    switcher->setAnchorPoint({ 0.5f, 0.5f });
    switcher->setContentSize({ switcherW, switcherH });
    switcher->setPosition({ m_size.width / 2.f, m_size.height - 44.f });

    auto switcherMenu = CCMenu::create();
    switcherMenu->setPosition({ 0.f, 0.f });
    switcherMenu->setContentSize({ switcherW, switcherH });
    switcher->addChild(switcherMenu);

    auto addArrow = [&](bool next) {
        auto spr = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        spr->setScale(0.45f);
        if (next) spr->setFlipX(true);
        auto btn = CCMenuItemExt::createSpriteExtra(spr, [this, delta = next ? 1 : -1](auto) {
            auto count = static_cast<int>(usl::LIST_COUNT);
            auto nextType = usl::LIST_TYPES[static_cast<size_t>((static_cast<int>(m_type) + delta + count) % count)];
            selectList(nextType);
        });
        btn->setID(next ? "next-list-button" : "prev-list-button");
        btn->setPosition({ next ? switcherW - 10.f : 10.f, switcherH / 2.f });
        switcherMenu->addChild(btn);
    };
    addArrow(false);
    addArrow(true);

    m_listNameLabel = usl::ui::label(usl::listName(type), "bigFont.fnt", 0.5f);
    m_listNameLabel->limitLabelWidth(switcherW - 50.f, 0.5f, 0.2f);
    m_listNameLabel->setPosition({ switcherW / 2.f, switcherH / 2.f });
    m_listNameLabel->setID("list-name");
    switcher->addChild(m_listNameLabel);
    m_mainLayer->addChild(switcher, 5);

    m_spinner = LoadingSpinner::create(36.f);
    m_spinner->setPosition(frame->getPosition());
    m_mainLayer->addChild(m_spinner, 5);

    m_status = usl::ui::label("", "bigFont.fnt", 0.45f);
    m_status->setPosition(frame->getPosition());
    m_status->setVisible(false);
    m_mainLayer->addChild(m_status, 5);

    selectList(type);
    return true;
}

float USLListPopup::rowWidth() const {
    return m_scroll->getContentWidth();
}

void USLListPopup::selectList(usl::ListType type) {
    m_type = type;
    if (m_listNameLabel) {
        float switcherW = std::min(260.f, m_size.width - 60.f);
        m_listNameLabel->setString(usl::listName(type));
        m_listNameLabel->limitLabelWidth(switcherW - 50.f, 0.5f, 0.2f);
    }

    clearRows();
    m_status->setVisible(false);
    m_spinner->setVisible(true);
    load(type);
}

void USLListPopup::setStatus(std::string const& text) {
    m_spinner->setVisible(false);
    m_status->setString(text.c_str());
    m_status->limitLabelWidth(rowWidth() - 20.f, 0.45f, 0.2f);
    m_status->setVisible(!text.empty());
}

void USLListPopup::clearRows() {
    m_scroll->m_contentLayer->removeAllChildren();
    m_scroll->m_contentLayer->updateLayout();
}

CCNode* USLListPopup::rowBase(size_t index, float height) {
    auto row = CCNode::create();
    row->setContentSize({ rowWidth(), height });
    // Alternating browns of the game's own list cells.
    auto bg = CCLayerColor::create(index % 2 ? ccColor4B { 161, 88, 44, 255 } : ccColor4B { 194, 114, 62, 255 }, rowWidth(), height);
    row->addChild(bg, -1);
    return row;
}

void USLListPopup::addRow(CCNode* row) {
    m_scroll->m_contentLayer->addChild(row);
}

void USLListPopup::finishRows() {
    m_spinner->setVisible(false);
    m_scroll->m_contentLayer->updateLayout();
    m_scroll->scrollToTop();
}
