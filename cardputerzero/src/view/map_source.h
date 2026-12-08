/*
 * map_source.h -- what the map screen draws from: the map controller in
 * src/app, behind an interface so the view library does not link back
 * into the core one.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace view {

class MapSource {
public:
    virtual ~MapSource() = default;

    /* The map, labels clear of the top `top` rows, and the marker, into
     * px: w x h RGB565, stride w. */
    virtual void compose(uint16_t* px, int w, int h, int top) = 0;

    /* True once since the last call if the picture has changed. */
    virtual bool take_dirty() = 0;
};

} // namespace view
