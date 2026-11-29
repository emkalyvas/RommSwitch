// Search across every playable system, typed on the system keyboard.

#include "app/System.hpp"
#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/GameGrid.hpp"
#include "ui/screens/Screens.hpp"

namespace {

class SearchScreen : public Screen {
public:
    void update(App& app, const Input& in) override {
        // Open the keyboard after the first frame is drawn, so it doesn't pop over the old screen.
        if (!askedOnce_ && framesShown_ > 0) {
            askedOnce_ = true;
            ask(app);
            return;
        }
        if (in.pressed(Button::B)) {
            app.pop();
            return;
        }
        if (in.pressed(Button::Y) || (grid_.empty() && in.pressed(Button::A))) {
            ask(app);
            return;
        }
        grid_.update(in);
        if (in.pressed(Button::A) && grid_.focused()) app.push(Screens::game(*grid_.focused()));
    }

    void render(App& app, Gfx& g) override {
        ++framesShown_;
        Ui::background(g);
        Ui::header(g, term_.empty() ? "Search" : "\xE2\x80\x9C" + term_ + "\xE2\x80\x9D",
                   searched_ && !loading_ ? std::to_string(grid_.games().size()) + " found" : "");
        if (loading_) {
            Ui::spinner(g, Gfx::W / 2, Gfx::H / 2);
        } else if (!error_.empty()) {
            Ui::message(g, "Search failed", error_, Theme::Error);
        } else if (grid_.empty()) {
            Ui::message(g, searched_ ? "No games found" : "Search your library",
                        searched_ ? "Try another name, or part of one." : "Press A to type a game's name.");
        } else {
            grid_.render(app, g, 96, Gfx::H - 70);
        }
        if (grid_.empty())
            Ui::hints(g, {{Button::A, "Search"}, {Button::B, "Back"}});
        else
            Ui::hints(g, {{Button::A, "Details"}, {Button::Y, "New search"}, {Button::B, "Back"}});
    }

private:
    void ask(App& app) {
        auto typed = System::keyboard("Search games", "Game name", term_);
        if (!typed) return;
        std::string term = *typed;
        if (term.find_first_not_of(' ') == std::string::npos) return;
        term_ = term;
        loading_ = true;
        error_.clear();
        auto lib = app.library();
        std::vector<int> ids = lib ? lib->platformIds() : std::vector<int>{};
        auto client = app.client();
        bool wantStream = app.settings().streamMode;
        app.async<std::vector<Rom>>(
            shared_from_this(),
            [client, term, ids, wantStream]() mutable {
                // Opened before the home screen finished loading: fetch the systems now.
                if (ids.empty()) ids = LibraryLoader::library(*client, wantStream).platformIds();
                return LibraryLoader::search(*client, term, ids);
            },
            [this](std::vector<Rom> found) {
                loading_ = false;
                searched_ = true;
                grid_.set(std::move(found));
            },
            [this](const ApiError& e) {
                loading_ = false;
                error_ = e.message();
            });
    }

    GameGrid grid_;
    std::string term_;
    std::string error_;
    bool loading_ = false;
    bool searched_ = false;
    bool askedOnce_ = false;
    int framesShown_ = 0;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> search() { return std::make_shared<SearchScreen>(); }
}  // namespace Screens
