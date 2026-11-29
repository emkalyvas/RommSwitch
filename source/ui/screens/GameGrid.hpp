#pragma once

#include <vector>

#include "core/Models.hpp"
#include "ui/App.hpp"

// A scrolling grid of game cards, shared by the system and search screens.
class GameGrid {
public:
    static constexpr int COLUMNS = 6;

    void set(std::vector<Rom> games);
    void append(const std::vector<Rom>& games);
    const std::vector<Rom>& games() const { return games_; }
    bool empty() const { return games_.empty(); }
    const Rom* focused() const;
    int focusIndex() const { return focus_; }

    // Moves focus; returns true when it moved.
    bool update(const Input& in);
    void render(App& app, Gfx& g, int top, int bottom);

private:
    std::vector<Rom> games_;
    int focus_ = 0;
    float scrollY_ = 0;
};
