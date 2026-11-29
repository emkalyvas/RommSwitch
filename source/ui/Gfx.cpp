#include "ui/Gfx.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

// Byte offsets of UTF-8 character starts, plus the end.
std::vector<size_t> charStarts(const std::string& s) {
    std::vector<size_t> out;
    for (size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) out.push_back(i);
    }
    out.push_back(s.size());
    return out;
}

const char* ELLIPSIS = "\xE2\x80\xA6";

}  // namespace

bool Gfx::init(SDL_Renderer* renderer, const void* fontData, size_t fontSize) {
    renderer_ = renderer;
    fontData_ = fontData;
    fontSize_ = fontSize;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    return font(24) != nullptr;
}

void Gfx::shutdown() {
    for (auto& [key, t] : textCache_) SDL_DestroyTexture(t.tex);
    textCache_.clear();
    for (auto& [size, f] : fonts_) TTF_CloseFont(f);
    fonts_.clear();
}

TTF_Font* Gfx::font(int size) {
    auto it = fonts_.find(size);
    if (it != fonts_.end()) return it->second;
    SDL_RWops* rw = SDL_RWFromConstMem(fontData_, static_cast<int>(fontSize_));
    TTF_Font* f = rw ? TTF_OpenFontRW(rw, 1, size) : nullptr;
    if (f) TTF_SetFontHinting(f, TTF_HINTING_LIGHT);
    fonts_[size] = f;
    return f;
}

void Gfx::beginFrame() {
    ++frame_;
    SDL_SetRenderDrawColor(renderer_, Theme::Background.r, Theme::Background.g, Theme::Background.b, 255);
    SDL_RenderClear(renderer_);
}

void Gfx::endFrame() {
    SDL_RenderPresent(renderer_);
    if (frame_ % 120 == 0) evictText();
}

void Gfx::evictText() {
    for (auto it = textCache_.begin(); it != textCache_.end();) {
        if (frame_ - it->second.lastUsed > 180) {
            SDL_DestroyTexture(it->second.tex);
            it = textCache_.erase(it);
        } else {
            ++it;
        }
    }
}

const Gfx::CachedText* Gfx::cached(const std::string& key, const std::string& s, int size, Color color,
                                   int wrapWidth) {
    auto it = textCache_.find(key);
    if (it != textCache_.end()) {
        it->second.lastUsed = frame_;
        return &it->second;
    }
    TTF_Font* f = font(size);
    if (!f || s.empty()) return nullptr;
    SDL_Color c{color.r, color.g, color.b, 255};
    SDL_Surface* surf = wrapWidth > 0 ? TTF_RenderUTF8_Blended_Wrapped(f, s.c_str(), c, static_cast<Uint32>(wrapWidth))
                                      : TTF_RenderUTF8_Blended(f, s.c_str(), c);
    if (!surf) return nullptr;
    CachedText t;
    t.tex = SDL_CreateTextureFromSurface(renderer_, surf);
    t.w = surf->w;
    t.h = surf->h;
    t.lastUsed = frame_;
    SDL_FreeSurface(surf);
    if (!t.tex) return nullptr;
    SDL_SetTextureBlendMode(t.tex, SDL_BLENDMODE_BLEND);
    return &(textCache_[key] = t);
}

int Gfx::textWidth(const std::string& s, int size) {
    if (s.empty()) return 0;
    std::string key = std::to_string(size) + "|" + s;
    auto it = widthCache_.find(key);
    if (it != widthCache_.end()) return it->second;
    TTF_Font* f = font(size);
    int w = 0, h = 0;
    if (f) TTF_SizeUTF8(f, s.c_str(), &w, &h);
    if (widthCache_.size() > 8000) widthCache_.clear();
    widthCache_[key] = w;
    return w;
}

int Gfx::lineHeight(int size) {
    TTF_Font* f = font(size);
    return f ? TTF_FontLineSkip(f) : size;
}

std::string Gfx::ellipsize(const std::string& s, int size, int maxWidth) {
    if (maxWidth <= 0 || textWidth(s, size) <= maxWidth) return s;
    std::string key = std::to_string(size) + "|" + std::to_string(maxWidth) + "|" + s;
    auto hit = fitCache_.find(key);
    if (hit != fitCache_.end()) return hit->second;
    if (fitCache_.size() > 2000) fitCache_.clear();
    return fitCache_[key] = ellipsizeUncached(s, size, maxWidth);
}

std::string Gfx::ellipsizeUncached(const std::string& s, int size, int maxWidth) {
    auto starts = charStarts(s);
    // Binary search the longest prefix that fits with the ellipsis.
    size_t lo = 0, hi = starts.size() - 1;
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (textWidth(s.substr(0, starts[mid]) + ELLIPSIS, size) <= maxWidth) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    std::string prefix = s.substr(0, starts[lo]);
    while (!prefix.empty() && prefix.back() == ' ') prefix.pop_back();
    return prefix + ELLIPSIS;
}

int Gfx::text(const std::string& s, int x, int y, int size, Color color, Align align, int maxWidth) {
    if (s.empty()) return 0;
    std::string shown = ellipsize(s, size, maxWidth);
    char key[64];
    std::snprintf(key, sizeof key, "%d|%02x%02x%02x|", size, color.r, color.g, color.b);
    const CachedText* t = cached(key + shown, shown, size, color, 0);
    if (!t) return 0;
    int dx = align == Align::Center ? x - t->w / 2 : align == Align::Right ? x - t->w : x;
    SDL_Rect dst{dx, y, t->w, t->h};
    SDL_SetTextureAlphaMod(t->tex, color.a);
    SDL_RenderCopy(renderer_, t->tex, nullptr, &dst);
    return t->w;
}

int Gfx::textBox(const std::string& s, int x, int y, int w, int h, int size, Color color, int scrollY) {
    if (s.empty()) return 0;
    char key[64];
    std::snprintf(key, sizeof key, "%d|%02x%02x%02x|w%d|", size, color.r, color.g, color.b, w);
    const CachedText* t = cached(key + s, s, size, color, w);
    if (!t) return 0;
    int visible = std::max(0, std::min(h, t->h - scrollY));
    if (visible > 0) {
        SDL_Rect src{0, scrollY, t->w, visible};
        SDL_Rect dst{x, y, t->w, visible};
        SDL_SetTextureAlphaMod(t->tex, color.a);
        SDL_RenderCopy(renderer_, t->tex, &src, &dst);
    }
    return t->h;
}

std::vector<std::string> Gfx::wrapLines(const std::string& s, int size, int width, int maxLines) {
    std::string key = std::to_string(size) + "|" + std::to_string(width) + "|" + std::to_string(maxLines) + "|" + s;
    auto hit = wrapCache_.find(key);
    if (hit != wrapCache_.end()) return hit->second;
    if (wrapCache_.size() > 2000) wrapCache_.clear();
    return wrapCache_[key] = wrapLinesUncached(s, size, width, maxLines);
}

std::vector<std::string> Gfx::wrapLinesUncached(const std::string& s, int size, int width, int maxLines) {
    std::vector<std::string> lines;
    std::string rest = s;
    while (!rest.empty() && static_cast<int>(lines.size()) < maxLines) {
        if (static_cast<int>(lines.size()) == maxLines - 1 || textWidth(rest, size) <= width) {
            lines.push_back(ellipsize(rest, size, width));
            break;
        }
        // The longest run of whole words that fits; a single long word is cut by character.
        size_t cut = 0;
        size_t pos = 0;
        while (true) {
            size_t space = rest.find(' ', pos);
            size_t end = space == std::string::npos ? rest.size() : space;
            if (textWidth(rest.substr(0, end), size) > width) break;
            cut = end;
            if (space == std::string::npos) break;
            pos = space + 1;
        }
        if (cut == 0) {
            auto starts = charStarts(rest);
            size_t i = 1;
            while (i < starts.size() && textWidth(rest.substr(0, starts[i]), size) <= width) ++i;
            cut = starts[std::max<size_t>(1, i - 1)];
        }
        lines.push_back(rest.substr(0, cut));
        size_t next = rest.find_first_not_of(' ', cut);
        rest = next == std::string::npos ? "" : rest.substr(next);
    }
    return lines;
}

void Gfx::fillRect(int x, int y, int w, int h, Color c) {
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    SDL_Rect r{x, y, w, h};
    SDL_RenderFillRect(renderer_, &r);
}

void Gfx::rowSpan(int x, int, int w, int h, int radius, int row, int& x0, int& x1) {
    int inset = 0;
    int r = std::min(radius, std::min(w, h) / 2);
    int dy = -1;
    if (row < r) dy = r - row;
    else if (row >= h - r) dy = row - (h - r) + 1;
    if (dy > 0) {
        float fy = dy - 0.5f;
        inset = r - static_cast<int>(std::lround(std::sqrt(std::max(0.0f, r * r - fy * fy))));
    }
    x0 = x + inset;
    x1 = x + w - inset;
}

void Gfx::fillRoundRect(int x, int y, int w, int h, int radius, Color c) {
    if (w <= 0 || h <= 0) return;
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    int r = std::min(radius, std::min(w, h) / 2);
    std::vector<SDL_Rect> rects;
    rects.reserve(2 * r + 1);
    for (int row = 0; row < r; ++row) {
        int x0, x1;
        rowSpan(x, y, w, h, r, row, x0, x1);
        rects.push_back({x0, y + row, x1 - x0, 1});
        rects.push_back({x0, y + h - 1 - row, x1 - x0, 1});
    }
    rects.push_back({x, y + r, w, h - 2 * r});
    SDL_RenderFillRects(renderer_, rects.data(), static_cast<int>(rects.size()));
}

void Gfx::strokeRoundRect(int x, int y, int w, int h, int radius, int t, Color c) {
    if (w <= 0 || h <= 0) return;
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    int ir = std::max(0, radius - t);
    std::vector<SDL_Rect> rects;
    rects.reserve(h * 2);
    for (int row = 0; row < h; ++row) {
        int ox0, ox1;
        rowSpan(x, y, w, h, radius, row, ox0, ox1);
        int innerRow = row - t;
        if (innerRow < 0 || innerRow >= h - 2 * t) {
            rects.push_back({ox0, y + row, ox1 - ox0, 1});
        } else {
            int ix0, ix1;
            rowSpan(x + t, y + t, w - 2 * t, h - 2 * t, ir, innerRow, ix0, ix1);
            rects.push_back({ox0, y + row, ix0 - ox0, 1});
            rects.push_back({ix1, y + row, ox1 - ix1, 1});
        }
    }
    SDL_RenderFillRects(renderer_, rects.data(), static_cast<int>(rects.size()));
}

void Gfx::fillCircle(int cx, int cy, int radius, Color c) {
    fillRoundRect(cx - radius, cy - radius, radius * 2, radius * 2, radius, c);
}

void Gfx::verticalGradient(int x, int y, int w, int h, Color top, Color bottom) {
    for (int i = 0; i < h; i += 2) {
        float t = h > 1 ? static_cast<float>(i) / (h - 1) : 0.f;
        Color c{static_cast<uint8_t>(top.r + (bottom.r - top.r) * t), static_cast<uint8_t>(top.g + (bottom.g - top.g) * t),
                static_cast<uint8_t>(top.b + (bottom.b - top.b) * t), static_cast<uint8_t>(top.a + (bottom.a - top.a) * t)};
        fillRect(x, y + i, w, std::min(2, h - i), c);
    }
}

void Gfx::image(SDL_Texture* tex, int x, int y, int w, int h, Fit fit, uint8_t alpha) {
    if (!tex) return;
    int tw = 0, th = 0;
    SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    SDL_SetTextureAlphaMod(tex, alpha);
    float boxAspect = static_cast<float>(w) / h;
    float texAspect = static_cast<float>(tw) / th;
    if (fit == Fit::Cover) {
        SDL_Rect src{0, 0, tw, th};
        if (texAspect > boxAspect) {
            src.w = static_cast<int>(th * boxAspect);
            src.x = (tw - src.w) / 2;
        } else {
            src.h = static_cast<int>(tw / boxAspect);
            src.y = (th - src.h) / 2;
        }
        SDL_Rect dst{x, y, w, h};
        SDL_RenderCopy(renderer_, tex, &src, &dst);
    } else {
        SDL_Rect dst{x, y, w, h};
        if (texAspect > boxAspect) {
            dst.h = static_cast<int>(w / texAspect);
            dst.y = y + (h - dst.h) / 2;
        } else {
            dst.w = static_cast<int>(h * texAspect);
            dst.x = x + (w - dst.w) / 2;
        }
        SDL_RenderCopy(renderer_, tex, nullptr, &dst);
    }
}

void Gfx::pushClip(int x, int y, int w, int h) {
    SDL_Rect r{x, y, w, h};
    if (!clips_.empty()) {
        SDL_Rect out;
        if (!SDL_IntersectRect(&clips_.back(), &r, &out)) out = {x, y, 0, 0};
        r = out;
    }
    clips_.push_back(r);
    SDL_RenderSetClipRect(renderer_, &clips_.back());
}

void Gfx::popClip() {
    if (!clips_.empty()) clips_.pop_back();
    SDL_RenderSetClipRect(renderer_, clips_.empty() ? nullptr : &clips_.back());
}
