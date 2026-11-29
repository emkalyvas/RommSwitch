#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/Models.hpp"
#include "ui/Gfx.hpp"
#include "ui/Images.hpp"
#include "ui/Input.hpp"

// Shared drawing for every screen, sized for a 1280x720 handheld screen.
namespace Ui {

inline constexpr int MARGIN = 56;
inline constexpr int CARD_W = 168;
inline constexpr int CARD_H = 224;  // 3:4 covers
inline constexpr int CARD_GAP = 28;
inline constexpr int CARD_TITLE_SIZE = 18;
// Height of a card with its two title lines, without the gap below.
inline constexpr int CARD_BLOCK_H = CARD_H + 12 + 2 * 24;
// How far a focused card grows on each side. Neighbours are spaced to make room, so focus
// never moves anything else.
inline constexpr int FOCUS_GROW = 7;

void background(Gfx& g);
void header(Gfx& g, const std::string& title, const std::string& right = "");

struct Hint {
    Button button;
    std::string label;
};
// Button hints in the bottom-right corner, Switch style.
void hints(Gfx& g, const std::vector<Hint>& items);
void buttonGlyph(Gfx& g, int cx, int cy, Button b, int radius = 14);

void spinner(Gfx& g, int cx, int cy, int radius = 22);
// A centered title + body, for loading failures and empty states.
void message(Gfx& g, const std::string& title, const std::string& body, Color titleColor = Theme::TextPrimary);

void romCard(Gfx& g, ImageCache& images, const std::string& coverUrl, const std::string& title,
             const std::string& subtitle, int x, int y, bool focused, bool downloaded);
void platformCard(Gfx& g, const Platform& p, int x, int y, int w, int h, bool focused);
void actionButton(Gfx& g, const std::string& label, int x, int y, int w, int h, bool focused, bool primary,
                  bool enabled = true);
void progressBar(Gfx& g, int x, int y, int w, int h, float fraction);
void dim(Gfx& g, uint8_t alpha = 170);
// A panel in the middle of the screen; returns its rectangle via the out params.
void panel(Gfx& g, int w, int h, int& x, int& y);

// Moves a scroll position toward its target a little each frame.
float approach(float current, float target);

// A yes/no question over the current screen.
class Confirm {
public:
    void open(std::string title, std::string body, std::string confirmLabel, std::function<void()> onConfirm);
    bool isOpen() const { return open_; }
    // True when it consumed the input.
    bool update(const Input& in);
    void render(Gfx& g);

private:
    bool open_ = false;
    int focus_ = 1;  // 0 = confirm, 1 = cancel: the safe choice first
    std::string title_, body_, confirmLabel_;
    std::function<void()> onConfirm_;
};

}  // namespace Ui
