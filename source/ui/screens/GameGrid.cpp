#include "ui/screens/GameGrid.hpp"

#include <algorithm>

#include "ui/Widgets.hpp"

namespace {
constexpr int ROW_STEP = Ui::CARD_BLOCK_H + Ui::CARD_GAP;
constexpr int GRID_W = GameGrid::COLUMNS * Ui::CARD_W + (GameGrid::COLUMNS - 1) * Ui::CARD_GAP;
constexpr int LEFT = (Gfx::W - GRID_W) / 2;
}  // namespace

void GameGrid::set(std::vector<Rom> games) {
    games_ = std::move(games);
    focus_ = 0;
    scrollY_ = 0;
}

void GameGrid::append(const std::vector<Rom>& games) { games_.insert(games_.end(), games.begin(), games.end()); }

const Rom* GameGrid::focused() const {
    return focus_ >= 0 && focus_ < static_cast<int>(games_.size()) ? &games_[focus_] : nullptr;
}

bool GameGrid::update(const Input& in) {
    int n = static_cast<int>(games_.size());
    if (n == 0) return false;
    int before = focus_;
    if (in.pressed(Button::Left) && focus_ % COLUMNS > 0) --focus_;
    if (in.pressed(Button::Right) && focus_ % COLUMNS < COLUMNS - 1 && focus_ + 1 < n) ++focus_;
    if (in.pressed(Button::Up) && focus_ >= COLUMNS) focus_ -= COLUMNS;
    if (in.pressed(Button::Down)) {
        if (focus_ + COLUMNS < n) {
            focus_ += COLUMNS;
        } else if (focus_ / COLUMNS < (n - 1) / COLUMNS) {
            focus_ = n - 1;  // the last row is short: land on its last card
        }
    }
    // L/R page through the grid.
    if (in.pressed(Button::L)) focus_ = std::max(focus_ % COLUMNS, focus_ - 3 * COLUMNS);
    if (in.pressed(Button::R)) focus_ = std::min(n - 1, focus_ + 3 * COLUMNS);
    return focus_ != before;
}

void GameGrid::render(App& app, Gfx& g, int top, int bottom) {
    int visibleH = bottom - top;
    int focusRow = focus_ / COLUMNS;
    // Keep the focused row on screen, preferring to show the row above it too.
    float target = scrollY_;
    float rowTop = static_cast<float>(focusRow * ROW_STEP);
    if (rowTop - target > visibleH - ROW_STEP) target = rowTop - (visibleH - ROW_STEP);
    if (rowTop - target < 0) target = rowTop;
    scrollY_ = Ui::approach(scrollY_, std::max(0.f, target));

    g.pushClip(0, top - 16, Gfx::W, visibleH + 16);
    int rows = (static_cast<int>(games_.size()) + COLUMNS - 1) / COLUMNS;
    int firstRow = std::max(0, static_cast<int>(scrollY_) / ROW_STEP - 1);
    int lastRow = std::min(rows - 1, firstRow + visibleH / ROW_STEP + 2);
    const std::string& server = app.settings().server;
    for (int r = firstRow; r <= lastRow; ++r) {
        for (int c = 0; c < COLUMNS; ++c) {
            int i = r * COLUMNS + c;
            if (i >= static_cast<int>(games_.size())) break;
            const Rom& rom = games_[i];
            int x = LEFT + c * (Ui::CARD_W + Ui::CARD_GAP);
            int y = top + 8 + r * ROW_STEP - static_cast<int>(scrollY_);
            Ui::romCard(g, app.images(), app.coverUrl(rom), rom.title(), "", x, y, i == focus_,
                        app.downloads().has(server, rom.id));
        }
    }
    g.popClip();
}
