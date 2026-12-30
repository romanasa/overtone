#pragma once
#include "ProfileSearch.h"

namespace heq::suggest {

// Both inputs use libraryText's case, accent and punctuation folding. Unlike
// manual search, require the entire model, including every digit and suffix.
inline std::vector<size_t> headphones(const search::Index& catalog, const search::Text& name) {
    const std::u16string_view key = name.joined;
    if (key.size() < 4 || std::all_of(key.begin(), key.end(), search::digit)) return {};
    const bool numbered = std::any_of(key.begin(), key.end(), search::digit);

    constexpr size_t limit = 3;
    std::vector<size_t> full, models;
    bool ambiguous = false;
    // The first two rows are the flat and test presets, never headphones.
    for (size_t i = 2; i < catalog.size(); ++i) {
        const auto& product = catalog[i].name;
        if (product.words.size() < 2 || product.words.front() == u"unknown") continue;
        const std::u16string_view title = product.joined;
        if (title == key) {
            full.push_back(i);
            if (full.size() == limit) break;
            continue;
        }

        // Bluetooth names often omit the manufacturer. Accept a model code
        // (WH-1000XM5) or a distinctive phrase (AirPods Max), never one
        // unnumbered word such as "Headphones" or part of a model code.
        if (!numbered && (product.words.size() < 3 || key.size() < 8)) continue;
        if (title.substr(product.words.front().size()) != key) continue;
        if (!models.empty() && catalog[models.front()].name.joined != title) ambiguous = true;
        if (models.size() < limit) models.push_back(i);
    }
    if (!full.empty()) return full;
    if (ambiguous) return {};
    return models;
}

} // namespace heq::suggest
