#pragma once

#include <RmlUi/Core/Types.h>

#include <vector>

namespace mu::ui::window
{
enum class JewelBankAction
{
    Deposit = 1,
    Withdraw = 2,
};

struct JewelBankRow
{
    Rml::String key;
    Rml::String label;
    Rml::String countText;
    bool hasBalance = false;

    bool operator==(const JewelBankRow&) const = default;
};

struct JewelBankRmlModel
{
    float textPx = 0.f;
    float smallTextPx = 0.f;

    int page = 0; // 0 = Page 1 (Zen + 10 Jewels), 1 = Page 2 (Pets / Event Boxes / Medals / Lucky Coin)

    Rml::String title;
    Rml::String stepLabel;
    Rml::String refreshLabel;
    Rml::String depositAllLabel;
    Rml::String pageToggleLabel;
    Rml::String autoDepositLabel;
    bool autoDeposit = false;
    Rml::String shortcutHint;

    Rml::String zenLabel;
    Rml::String zenCountText;
    bool zenHasBalance = false;

    std::vector<JewelBankRow> rows;
    Rml::String exitTooltip;
};
} // namespace mu::ui::window
