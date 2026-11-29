#include "ui/Widgets.hpp"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>

namespace Ui {

void background(Gfx& g) {
    // A faint brand glow at the top.
    g.verticalGradient(0, 0, Gfx::W, 260, Theme::BrandDeep.withAlpha(70), Theme::Background.withAlpha(0));
}

void header(Gfx& g, const std::string& title, const std::string& right) {
    g.text(title, MARGIN, 26, 34, Theme::BrandSoft, Align::Left, Gfx::W - 2 * MARGIN - 300);
    if (!right.empty()) g.text(right, Gfx::W - MARGIN, 36, 20, Theme::TextSecondary, Align::Right, 360);
}

void buttonGlyph(Gfx& g, int cx, int cy, Button b, int radius) {
    const char* label = "?";
    switch (b) {
        case Button::A: label = "A"; break;
        case Button::B: label = "B"; break;
        case Button::X: label = "X"; break;
        case Button::Y: label = "Y"; break;
        case Button::L: label = "L"; break;
        case Button::R: label = "R"; break;
        case Button::ZL: label = "ZL"; break;
        case Button::ZR: label = "ZR"; break;
        case Button::Plus: label = "+"; break;
        case Button::Minus: label = "\xE2\x88\x92"; break;  // −
        default: label = "\xE2\x9C\x9A"; break;
    }
    bool pill = b == Button::L || b == Button::R || b == Button::ZL || b == Button::ZR;
    int w = pill ? radius * 2 + 14 : radius * 2;
    g.fillRoundRect(cx - w / 2, cy - radius, w, radius * 2, radius, Theme::TextPrimary);
    int size = radius + 2;
    g.text(label, cx, cy - g.lineHeight(size) / 2, size, Theme::Background, Align::Center);
}

void hints(Gfx& g, const std::vector<Hint>& items) {
    const int y = Gfx::H - 34;
    g.fillRect(MARGIN, Gfx::H - 64, Gfx::W - 2 * MARGIN, 1, Theme::SurfaceHigh);
    int x = Gfx::W - MARGIN;
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        int w = g.textWidth(it->label, 20);
        x -= w;
        g.text(it->label, x, y - g.lineHeight(20) / 2, 20, Theme::TextPrimary);
        bool pill = it->button == Button::L || it->button == Button::R || it->button == Button::ZL ||
                    it->button == Button::ZR;
        int glyphW = pill ? 42 : 28;
        x -= 8 + glyphW / 2;
        buttonGlyph(g, x, y, it->button);
        x -= glyphW / 2 + 28;
    }
}

void spinner(Gfx& g, int cx, int cy, int radius) {
    const int dots = 10;
    double t = SDL_GetTicks() / 1000.0;
    int lead = static_cast<int>(t * dots * 1.2) % dots;
    for (int i = 0; i < dots; ++i) {
        double a = 2 * M_PI * i / dots - M_PI / 2;
        int age = (lead - i + dots) % dots;
        uint8_t alpha = static_cast<uint8_t>(std::max(40, 255 - age * 24));
        g.fillCircle(cx + static_cast<int>(std::cos(a) * radius), cy + static_cast<int>(std::sin(a) * radius), 4,
                     Theme::BrandSoft.withAlpha(alpha));
    }
}

void message(Gfx& g, const std::string& title, const std::string& body, Color titleColor) {
    const int w = 820;
    int x = (Gfx::W - w) / 2;
    int y = Gfx::H / 2 - 90;
    g.text(title, Gfx::W / 2, y, 30, titleColor, Align::Center, w);
    auto lines = g.wrapLines(body, 22, w, 6);
    int ly = y + 56;
    for (const auto& line : lines) {
        g.text(line, Gfx::W / 2, ly, 22, Theme::TextSecondary, Align::Center);
        ly += g.lineHeight(22);
    }
    (void)x;
}

void romCard(Gfx& g, ImageCache& images, const std::string& coverUrl, const std::string& title,
             const std::string& subtitle, int x, int y, bool focused, bool downloaded) {
    int grow = focused ? FOCUS_GROW : 0;
    int cx = x - grow, cy = y - grow, cw = CARD_W + 2 * grow, ch = CARD_H + 2 * grow;
    g.fillRoundRect(cx, cy, cw, ch, 10, Theme::SurfaceHigh);
    SDL_Texture* tex = images.get(coverUrl);
    if (tex) {
        g.image(tex, cx, cy, cw, ch, Fit::Cover);
    } else {
        auto lines = g.wrapLines(title, 18, cw - 24, 4);
        int ty = cy + ch / 2 - static_cast<int>(lines.size()) * g.lineHeight(18) / 2;
        for (const auto& l : lines) {
            g.text(l, cx + cw / 2, ty, 18, Theme::TextSecondary, Align::Center);
            ty += g.lineHeight(18);
        }
    }
    if (downloaded) {
        // A small "on this Switch" badge.
        g.fillRoundRect(cx + cw - 36, cy + 8, 28, 28, 14, Theme::Brand);
        g.text("\xE2\x86\x93", cx + cw - 22, cy + 8 + 1, 20, Theme::White, Align::Center);
    }
    if (focused) g.strokeRoundRect(cx - 3, cy - 3, cw + 6, ch + 6, 12, 3, Theme::BrandSoft);

    int ty = y + CARD_H + 12;
    Color c = focused ? Theme::TextPrimary : Theme::TextSecondary;
    auto lines = g.wrapLines(title, CARD_TITLE_SIZE, CARD_W, subtitle.empty() ? 2 : 1);
    for (const auto& l : lines) {
        g.text(l, x, ty, CARD_TITLE_SIZE, c);
        ty += 24;
    }
    if (!subtitle.empty()) g.text(subtitle, x, ty, 16, Theme::BrandSoft, Align::Left, CARD_W);
}

void platformCard(Gfx& g, const Platform& p, int x, int y, int w, int h, bool focused) {
    int grow = focused ? FOCUS_GROW / 2 + 2 : 0;
    int cx = x - grow, cy = y - grow, cw = w + 2 * grow, ch = h + 2 * grow;
    g.fillRoundRect(cx, cy, cw, ch, 12, focused ? Theme::BrandDeep : Theme::SurfaceHigh);
    auto lines = g.wrapLines(p.title(), 22, cw - 32, 2);
    int ty = cy + 18;
    for (const auto& l : lines) {
        g.text(l, cx + 16, ty, 22, Theme::TextPrimary);
        ty += g.lineHeight(22);
    }
    std::string count = std::to_string(p.romCount) + (p.romCount == 1 ? " game" : " games");
    g.text(count, cx + 16, cy + ch - 36, 17, focused ? Theme::BrandSoft : Theme::TextSecondary);
    if (focused) g.strokeRoundRect(cx - 3, cy - 3, cw + 6, ch + 6, 14, 3, Theme::BrandSoft);
}

void actionButton(Gfx& g, const std::string& label, int x, int y, int w, int h, bool focused, bool primary,
                  bool enabled) {
    Color fill = primary ? Theme::Brand : Theme::SurfaceHigh;
    if (!enabled) fill = Theme::Surface;
    if (focused && enabled) fill = primary ? Color{0x9D, 0x74, 0xF8} : Color{0x3A, 0x30, 0x4D};
    g.fillRoundRect(x, y, w, h, h / 2, fill);
    if (focused) g.strokeRoundRect(x - 4, y - 4, w + 8, h + 8, h / 2 + 4, 3, Theme::BrandSoft);
    Color text = enabled ? Theme::White : Theme::TextSecondary.withAlpha(150);
    g.text(label, x + w / 2, y + (h - g.lineHeight(22)) / 2, 22, text, Align::Center, w - 24);
}

void progressBar(Gfx& g, int x, int y, int w, int h, float fraction) {
    fraction = std::clamp(fraction, 0.f, 1.f);
    g.fillRoundRect(x, y, w, h, h / 2, Theme::SurfaceHigh);
    int fw = static_cast<int>(w * fraction);
    if (fw >= h) g.fillRoundRect(x, y, fw, h, h / 2, Theme::Brand);
}

void dim(Gfx& g, uint8_t alpha) { g.fillRect(0, 0, Gfx::W, Gfx::H, Theme::Black.withAlpha(alpha)); }

void panel(Gfx& g, int w, int h, int& x, int& y) {
    x = (Gfx::W - w) / 2;
    y = (Gfx::H - h) / 2;
    g.fillRoundRect(x, y, w, h, 20, Theme::Surface);
    g.strokeRoundRect(x, y, w, h, 20, 1, Theme::SurfaceHigh);
}

float approach(float current, float target) {
    float d = target - current;
    if (std::fabs(d) < 0.5f) return target;
    return current + d * 0.28f;
}

void Confirm::open(std::string title, std::string body, std::string confirmLabel, std::function<void()> onConfirm) {
    title_ = std::move(title);
    body_ = std::move(body);
    confirmLabel_ = std::move(confirmLabel);
    onConfirm_ = std::move(onConfirm);
    focus_ = 1;
    open_ = true;
}

bool Confirm::update(const Input& in) {
    if (!open_) return false;
    if (in.pressed(Button::Left)) focus_ = 0;
    if (in.pressed(Button::Right)) focus_ = 1;
    if (in.pressed(Button::B)) open_ = false;
    if (in.pressed(Button::A)) {
        open_ = false;
        if (focus_ == 0 && onConfirm_) onConfirm_();
    }
    return true;
}

void Confirm::render(Gfx& g) {
    if (!open_) return;
    dim(g);
    int x, y;
    panel(g, 680, 300, x, y);
    g.text(title_, x + 40, y + 34, 28, Theme::TextPrimary, Align::Left, 600);
    int ly = y + 88;
    for (const auto& l : g.wrapLines(body_, 21, 600, 3)) {
        g.text(l, x + 40, ly, 21, Theme::TextSecondary);
        ly += g.lineHeight(21);
    }
    actionButton(g, confirmLabel_, x + 40, y + 210, 280, 56, focus_ == 0, true);
    actionButton(g, "Cancel", x + 360, y + 210, 280, 56, focus_ == 1, false);
}

}  // namespace Ui
