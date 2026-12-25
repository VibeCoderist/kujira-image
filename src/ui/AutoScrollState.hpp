#pragma once

// Drag-to-scroll ("autoscroll") state shared by GalleryView and StripReaderView:
// the press origin plus the live pointer position drive direction and speed.

namespace kujira {

struct AutoScrollState {
    bool active = false;
    int origin_x = 0;
    int origin_y = 0;
    int cur_x = 0;
    int cur_y = 0;

    void begin(int x, int y) noexcept {
        active = true;
        origin_x = cur_x = x;
        origin_y = cur_y = y;
    }
    void move(int x, int y) noexcept { cur_x = x; cur_y = y; }
    void cancel() noexcept { active = false; }
};

} // namespace kujira