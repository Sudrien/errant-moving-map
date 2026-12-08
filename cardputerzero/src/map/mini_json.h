/*
 * mini_json.h -- enough JSON to read the maps page's regions: its
 * index.json and the GeoJSON outlines beside it. A tree of values, parsed
 * whole; no writer. cJSON is the Tab5's, an ESP-IDF managed component,
 * and not in this repository.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace errant::json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type{Type::Null};
    bool boolean{false};
    double number{0};
    std::string string;
    std::vector<Value> array;
    std::vector<std::pair<std::string, Value>> object;

    /* A member of an object, or nullptr. */
    const Value* get(const char* key) const;
    /* A member's string, or "". */
    std::string str(const char* key) const;
};

/* False with err (and where) on anything that is not one JSON value. */
bool parse(const std::string& text, Value& out, std::string& err);

} // namespace errant::json
