// One system's games, A to Z, loaded a page at a time as the player scrolls.

#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/GameGrid.hpp"
#include "ui/screens/Screens.hpp"

namespace {

class PlatformScreen : public Screen {
public:
    explicit PlatformScreen(Platform p) : platform_(std::move(p)) {}

    void onStart(App& app) override { loadMore(app); }

    void update(App& app, const Input& in) override {
        if (in.pressed(Button::B)) {
            app.pop();
            return;
        }
        if (in.pressed(Button::Y)) {
            app.push(Screens::search());
            return;
        }
        if (grid_.empty()) {
            if (!error_.empty() && in.pressed(Button::A)) loadMore(app);
            return;
        }
        grid_.update(in);
        if (in.pressed(Button::A) && grid_.focused()) app.push(Screens::game(*grid_.focused()));
        // Fetch the next page while the player is still two rows away from the end.
        int remaining = static_cast<int>(grid_.games().size()) - grid_.focusIndex();
        if (remaining <= 2 * GameGrid::COLUMNS && hasMore()) loadMore(app);
    }

    void render(App& app, Gfx& g) override {
        Ui::background(g);
        std::string count = total_ >= 0 ? std::to_string(total_) + (total_ == 1 ? " game" : " games") : "";
        Ui::header(g, platform_.title(), count);
        if (grid_.empty()) {
            if (loading_) Ui::spinner(g, Gfx::W / 2, Gfx::H / 2);
            else if (!error_.empty()) Ui::message(g, "Can't load these games", error_, Theme::Error);
            else Ui::message(g, "No games here", "RomM lists no games for this system.");
            Ui::hints(g, error_.empty() ? std::vector<Ui::Hint>{{Button::B, "Back"}}
                                        : std::vector<Ui::Hint>{{Button::A, "Try again"}, {Button::B, "Back"}});
            return;
        }
        grid_.render(app, g, 96, Gfx::H - 70);
        if (loading_) Ui::spinner(g, Gfx::W - Ui::MARGIN - 220, 50, 12);
        Ui::hints(g, {{Button::A, "Details"}, {Button::Y, "Search"}, {Button::B, "Back"}});
    }

private:
    bool hasMore() const {
        return !loading_ && error_.empty() && (total_ < 0 || static_cast<int>(grid_.games().size()) < total_) &&
               !reachedEnd_;
    }

    void loadMore(App& app) {
        if (loading_) return;
        loading_ = true;
        error_.clear();
        int offset = static_cast<int>(grid_.games().size());
        int id = platform_.id;
        app.async<RomPage>(
            shared_from_this(), [client = app.client(), id, offset] { return LibraryLoader::platformGames(*client, id, offset); },
            [this](RomPage page) {
                loading_ = false;
                if (page.total >= 0) total_ = page.total;
                if (page.items.size() < static_cast<size_t>(LibraryLoader::PAGE_SIZE)) reachedEnd_ = true;
                if (grid_.empty()) grid_.set(std::move(page.items));
                else grid_.append(page.items);
            },
            [this](const ApiError& e) {
                loading_ = false;
                error_ = e.message();
            });
    }

    Platform platform_;
    GameGrid grid_;
    int total_ = -1;
    bool loading_ = false;
    bool reachedEnd_ = false;
    std::string error_;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> platform(const Platform& p) { return std::make_shared<PlatformScreen>(p); }
}  // namespace Screens
