// The home rows: Continue playing, Systems, Recommended for you, Anniversaries and
// Recently added, limited to systems RetroArch can play on the Switch.

#include <algorithm>

#include "app/System.hpp"
#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/Screens.hpp"

namespace {

constexpr int TOP = 96;            // content starts below the header
constexpr int BOTTOM = Gfx::H - 70;  // and ends above the hints
constexpr int ROW_LABEL_H = 44;
constexpr int PLATFORM_W = 240;
constexpr int PLATFORM_H = 112;

struct Row {
    enum Kind { ContinuePlaying, Systems, Recommended, Anniversaries, RecentlyAdded } kind;
    std::string title;
    std::vector<Rom> games;
    std::vector<Platform> platforms;
    int focus = 0;
    float scrollX = 0;

    int count() const { return kind == Systems ? static_cast<int>(platforms.size()) : static_cast<int>(games.size()); }
    int step() const { return (kind == Systems ? PLATFORM_W : Ui::CARD_W) + Ui::CARD_GAP; }
    int height() const {
        return ROW_LABEL_H + (kind == Systems ? PLATFORM_H : Ui::CARD_BLOCK_H) + Ui::CARD_GAP + 6;
    }
};

class HomeScreen : public Screen {
public:
    void onStart(App& app) override { load(app); }
    // Coming back from a game: Continue playing may have changed.
    void onResume(App& app) override { load(app); }

    void update(App& app, const Input& in) override {
        if (in.pressed(Button::Plus)) {
            app.quit();
            return;
        }
        if (in.pressed(Button::Minus)) {
            app.push(Screens::settings());
            return;
        }
        if (in.pressed(Button::X)) {
            load(app);
            return;
        }
        if (in.pressed(Button::Y) && !rows_.empty()) {
            app.push(Screens::search());
            return;
        }
        if (rows_.empty()) {
            if (!error_.empty() && in.pressed(Button::A)) load(app);
            return;
        }

        Row& row = rows_[rowIndex_];
        if (in.pressed(Button::Up) && rowIndex_ > 0) --rowIndex_;
        if (in.pressed(Button::Down) && rowIndex_ + 1 < static_cast<int>(rows_.size())) ++rowIndex_;
        if (in.pressed(Button::Left) && row.focus > 0) --row.focus;
        if (in.pressed(Button::Right) && row.focus + 1 < row.count()) ++row.focus;
        // L/R jump a screenful along the row.
        if (in.pressed(Button::L)) row.focus = std::max(0, row.focus - 5);
        if (in.pressed(Button::R)) row.focus = std::min(row.count() - 1, row.focus + 5);
        if (in.pressed(Button::A)) {
            const Row& r = rows_[rowIndex_];
            if (r.kind == Row::Systems) {
                app.push(Screens::platform(r.platforms[r.focus]));
            } else {
                app.push(Screens::game(r.games[r.focus]));
            }
        }
    }

    void render(App& app, Gfx& g) override {
        Ui::background(g);
        std::string right = app.settings().username;
        if (auto lib = app.library(); lib && lib->streamMode) right = "Streaming" + (right.empty() ? "" : "  \xC2\xB7  " + right);
        Ui::header(g, "RommSwitch", right);

        if (rows_.empty()) {
            if (loading_) {
                Ui::spinner(g, Gfx::W / 2, Gfx::H / 2);
            } else if (!error_.empty()) {
                Ui::message(g, "Can't load your library", error_, Theme::Error);
            } else {
                Ui::message(g, "Nothing to play on the Switch yet",
                            "Your RomM library has no Switch games and no games for systems RetroArch can play here "
                            "(like NES, SNES, Game Boy, Mega Drive, N64 or PlayStation). Add some in RomM, then press X "
                            "to refresh.");
            }
            std::vector<Ui::Hint> h;
            if (!error_.empty()) h.push_back({Button::A, "Try again"});
            h.push_back({Button::X, "Refresh"});
            h.push_back({Button::Minus, "Settings"});
            h.push_back({Button::Plus, "Exit"});
            Ui::hints(g, h);
            return;
        }

        // Keep the focused row near the top of the content area.
        int target = 0;
        for (int i = 0; i < rowIndex_; ++i) target += rows_[i].height();
        scrollY_ = Ui::approach(scrollY_, static_cast<float>(target));

        g.pushClip(0, TOP - 16, Gfx::W, BOTTOM - TOP + 16);
        int y = TOP - static_cast<int>(scrollY_);
        for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
            Row& row = rows_[i];
            int h = row.height();
            if (y + h > TOP - 20 && y < BOTTOM) drawRow(app, g, row, y, i == rowIndex_);
            y += h;
        }
        g.popClip();
        if (loading_) Ui::spinner(g, Gfx::W - Ui::MARGIN - 300, 50, 12);

        bool systems = rows_[rowIndex_].kind == Row::Systems;
        Ui::hints(g, {{Button::A, systems ? "Open" : "Details"},
                      {Button::Y, "Search"},
                      {Button::X, "Refresh"},
                      {Button::Minus, "Settings"},
                      {Button::Plus, "Exit"}});
    }

private:
    void drawRow(App& app, Gfx& g, Row& row, int y, bool focusedRow) {
        g.text(row.title, Ui::MARGIN, y, 24, focusedRow ? Theme::TextPrimary : Theme::TextSecondary);
        int cardsY = y + ROW_LABEL_H;
        int step = row.step();
        int visibleW = Gfx::W - 2 * Ui::MARGIN;
        // Keep the focused card in view with one neighbour of lead room.
        float focusX = static_cast<float>(row.focus * step);
        float maxScroll = std::max(0.f, static_cast<float>(row.count() * step - Ui::CARD_GAP - visibleW));
        float target = row.scrollX;
        if (focusX - target > visibleW - 2 * step) target = focusX - (visibleW - 2 * step);
        if (focusX - target < step) target = focusX - step;
        target = std::clamp(target, 0.f, maxScroll);
        row.scrollX = Ui::approach(row.scrollX, target);

        int first = std::max(0, static_cast<int>(row.scrollX) / step - 1);
        int last = std::min(row.count() - 1, first + visibleW / step + 2);
        for (int i = first; i <= last; ++i) {
            int x = Ui::MARGIN + i * step - static_cast<int>(row.scrollX);
            bool focused = focusedRow && i == row.focus;
            if (row.kind == Row::Systems) {
                Ui::platformCard(g, row.platforms[i], x, cardsY, PLATFORM_W, PLATFORM_H, focused);
            } else {
                const Rom& rom = row.games[i];
                std::string sub = row.kind == Row::Anniversaries ? Dates::yearsAgoLabel(rom.firstReleaseDateMs, today_) : "";
                bool local = app.downloads().has(app.settings().server, rom.id);
                Ui::romCard(g, app.images(), app.coverUrl(rom), rom.title(), sub, x, cardsY, focused, local);
            }
        }
    }

    void load(App& app) {
        if (loading_) return;
        loading_ = true;
        if (rows_.empty()) error_.clear();
        auto client = app.client();
        Dates::Ymd today = System::today();
        bool wantStream = app.settings().streamMode;
        app.async<HomeData>(
            shared_from_this(), [client, today, wantStream] { return LibraryLoader::home(*client, today, wantStream); },
            [this, &app](HomeData data) {
                loading_ = false;
                error_.clear();
                today_ = data.today;
                app.setLibrary(data.library);
                apply(data);
            },
            [this](const ApiError& e) {
                loading_ = false;
                // Keep what is on screen when a refresh fails.
                if (rows_.empty()) error_ = e.message();
            });
    }

    // Rebuilds the rows, keeping focus on the same row kind and item where possible.
    void apply(const HomeData& data) {
        Row::Kind focusedKind = rows_.empty() ? Row::ContinuePlaying : rows_[rowIndex_].kind;
        std::vector<Row> old = std::move(rows_);
        rows_.clear();
        auto add = [&](Row::Kind kind, const std::string& title, const std::vector<Rom>& games) {
            if (games.empty()) return;
            Row r{kind, title, games, {}};
            rows_.push_back(std::move(r));
        };
        add(Row::ContinuePlaying, "Continue playing", data.continuePlaying);
        if (!data.library.platforms.empty()) {
            Row r{Row::Systems, "Systems", {}, data.library.platforms};
            rows_.push_back(std::move(r));
        }
        add(Row::Recommended, "Recommended for you", data.recommended);
        add(Row::Anniversaries, "Released on this day", data.anniversaries);
        add(Row::RecentlyAdded, "Recently added", data.recentlyAdded);

        rowIndex_ = 0;
        for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
            Row& r = rows_[i];
            for (const Row& o : old) {
                if (o.kind != r.kind || o.count() == 0) continue;
                r.scrollX = o.scrollX;
                // Same item if it is still there, else the same position.
                int id = o.kind == Row::Systems ? o.platforms[o.focus].id : o.games[o.focus].id;
                r.focus = std::min(o.focus, r.count() - 1);
                for (int j = 0; j < r.count(); ++j) {
                    int other = r.kind == Row::Systems ? r.platforms[j].id : r.games[j].id;
                    if (other == id) r.focus = j;
                }
            }
            if (r.kind == focusedKind) rowIndex_ = i;
        }
    }

    std::vector<Row> rows_;
    int rowIndex_ = 0;
    float scrollY_ = 0;
    bool loading_ = false;
    std::string error_;
    Dates::Ymd today_;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> home() { return std::make_shared<HomeScreen>(); }
}  // namespace Screens
