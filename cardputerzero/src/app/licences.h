/*
 * licences.h -- what the app is made of and under which licence, for the
 * licences page (settings, last row): the map data's attribution, which
 * the ODbL asks for wherever the map is shown, and every library, font
 * and data set in the package or drawn with. The full texts are in the
 * package's doc directory, which the page names.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

namespace app {

/* The page's text, translated headings, '\n' between lines. */
std::string licences_text();

/* The one line the GPS page ends with. */
const char* osm_attribution();

} // namespace app
