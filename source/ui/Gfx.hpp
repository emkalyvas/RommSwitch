#pragma once

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;
    Color withAlpha(uint8_t alpha) const { return {r, g, b, alpha}; }
};

// The app's palette.
namespace Theme {
inline constexpr Color Brand{0x8B, 0x5C, 0xF6};
inline constexpr Color BrandSoft{0xC4, 0xB5, 0xFD};
inline constexpr Color BrandDeep{0x4C, 0x1D, 0x95};
inline constexpr Color Background{0x0E, 0x0B, 0x16};
inline constexpr Color Surface{0x1A, 0x15, 0x26};
inline constexpr Color SurfaceHigh{0x2A, 0x22, 0x38};
inline constexpr Color TextPrimary{0xEC, 0xE7, 0xF5};
inline constexpr Color TextSecondary{0xB8, 0xAE, 0xCB};
inline constexpr Color Error{0xF8, 0x71, 0x71};
inline constexpr Color Warning{0xFB, 0xBF, 0x24};
inline constexpr Color White{0xFF, 0xFF, 0xFF};
inline constexpr Color Black{0x00, 0x00, 0x00};
}  // namespace Theme

enum class Align { Left, Center, Right };
enum class Fit { Cover, Contain };

// Immediate-mode drawing on top of SDL_Renderer, with the console's shared font and a
// texture cache for text (each string is rasterized once, then reused frame to frame).
class Gfx {
public:
    static constexpr int W = 1280;
    static constexpr int H = 720;

    bool init(SDL_Renderer* renderer, const void* fontData, size_t fontSize);
    void shutdown();

    SDL_Renderer* renderer() const { return renderer_; }
    uint64_t frame() const { return frame_; }

    void beginFrame();
    void endFrame();

    // Text. `maxWidth` > 0 ellipsizes with "…". Returns the drawn width.
    int text(const std::string& s, int x, int y, int size, Color color, Align align = Align::Left, int maxWidth = 0);
    // Wrapped text clipped to a box, scrolled up by `scrollY`. Returns the full text height.
    int textBox(const std::string& s, int x, int y, int w, int h, int size, Color color, int scrollY = 0);
    int textWidth(const std::string& s, int size);
    int lineHeight(int size);
    // Splits text into at most `maxLines` lines that fit `width`, ellipsizing the last.
    std::vector<std::string> wrapLines(const std::string& s, int size, int width, int maxLines);

    // Shapes.
    void fillRect(int x, int y, int w, int h, Color c);
    void fillRoundRect(int x, int y, int w, int h, int radius, Color c);
    void strokeRoundRect(int x, int y, int w, int h, int radius, int thickness, Color c);
    void fillCircle(int cx, int cy, int radius, Color c);
    void verticalGradient(int x, int y, int w, int h, Color top, Color bottom);

    // Images.
    void image(SDL_Texture* tex, int x, int y, int w, int h, Fit fit = Fit::Cover, uint8_t alpha = 255);

    void pushClip(int x, int y, int w, int h);
    void popClip();

private:
    struct CachedText {
        SDL_Texture* tex = nullptr;
        int w = 0, h = 0;
        uint64_t lastUsed = 0;
    };

    TTF_Font* font(int size);
    const CachedText* cached(const std::string& key, const std::string& s, int size, Color color, int wrapWidth);
    std::string ellipsize(const std::string& s, int size, int maxWidth);
    std::string ellipsizeUncached(const std::string& s, int size, int maxWidth);
    std::vector<std::string> wrapLinesUncached(const std::string& s, int size, int width, int maxLines);
    void evictText();
    void rowSpan(int x, int y, int w, int h, int radius, int row, int& x0, int& x1);

    SDL_Renderer* renderer_ = nullptr;
    const void* fontData_ = nullptr;
    size_t fontSize_ = 0;
    std::map<int, TTF_Font*> fonts_;
    std::unordered_map<std::string, CachedText> textCache_;
    // Measuring text is the slow part of drawing it: remember widths, fits and wraps.
    std::unordered_map<std::string, int> widthCache_;
    std::unordered_map<std::string, std::string> fitCache_;
    std::unordered_map<std::string, std::vector<std::string>> wrapCache_;
    std::vector<SDL_Rect> clips_;
    uint64_t frame_ = 0;
};
