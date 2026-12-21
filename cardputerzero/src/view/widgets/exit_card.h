/*
 * exit_card.h -- "Hold ESC for 3s to exit.", over whatever is shown, and
 * what ESC is doing meanwhile. The CardputerZero Store's exit hint, as
 * Defeatist Music Player draws it (its 9050).
 *
 * ESC does its own work -- back, cancel, clear -- when it is let go, so that
 * holding it to exit does not do that first. Half a second in, the card is
 * shown; let go after that, ESC does nothing. The 3 s are linux_input's.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "base_widget.h"

#include <cstdint>
#include <functional>
#include <string>

namespace app {
class AssetManager;
}

namespace view::widgets {

class ExitCard : public BaseWidgets {
public:
    // `words` is asked for each time the card is shown, and while it is.
    ExitCard(lv_obj_t* parent, app::AssetManager& assets, std::function<std::string()> words);
    ~ExitCard() override;

    void build() override;

    // Every key as it goes down, before anything else has it. True: it is
    // done with. ESC always is; any other key is if it closed the card.
    bool press(uint32_t key);
    // ESC let go. True: it was a tap, for the page to act on.
    bool release();
    // Whether ESC is down, and nothing was pressed on it.
    bool holding() const {
        return down_;
    }
    // A tap where there is nothing to go back to: the card, until a key.
    void tell();

private:
    bool visible() const;
    void show();
    void hide();
    void tick();

    app::AssetManager& assets_;
    std::function<std::string()> words_;
    std::string shown_;
    lv_obj_t* label_{nullptr};
    lv_timer_t* timer_{nullptr};
    uint32_t down_at_{0};
    bool down_{false};
    bool closed_{false}; // this press closed the card, and is no tap
};

} // namespace view::widgets
