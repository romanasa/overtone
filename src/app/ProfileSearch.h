#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace heq::search {

inline bool digit(char16_t c) { return c >= u'0' && c <= u'9'; }

// The caller folds case and accents and replaces punctuation with spaces.
// Keep word boundaries for typos and a joined spelling for HD 600 / HD600.
struct Text {
    std::u16string joined;
    std::vector<std::u16string> words;

    explicit Text(std::u16string_view text) {
        for (size_t start = text.find_first_not_of(u' '); start != text.npos; ) {
            const auto end = text.find(u' ', start);
            const auto word = text.substr(start, end - start);
            words.emplace_back(word);
            joined += word;
            if (end == text.npos) break;
            start = text.find_first_not_of(u' ', end);
        }
    }
};

struct Entry {
    Text name, details;
};
using Index = std::vector<Entry>;

// Optimal string alignment distance to a word or its prefix. A swap of
// adjacent letters costs one edit. Three rows suffice for the recurrence.
inline int prefixDistance(std::u16string_view query, std::u16string_view word) {
    constexpr size_t maxLetters = 32;
    constexpr int miss = 3;
    const size_t n = query.size();
    if (n < 4 || n > maxLetters) return miss;
    const size_t limit = n >= 8 ? 2 : 1;
    const size_t m = std::min(word.size(), n + limit);
    if (m + limit < n) return miss;

    int rows[3][maxLetters + 3];
    for (size_t j = 0; j <= m; ++j) rows[0][j] = int(j);
    for (size_t i = 1; i <= n; ++i) {
        auto *row = rows[i % 3];
        const auto *prev = rows[(i - 1) % 3];
        row[0] = int(i);
        int best = row[0];
        for (size_t j = 1; j <= m; ++j) {
            row[j] = std::min({row[j-1] + 1, prev[j] + 1, prev[j-1] + (query[i-1] != word[j-1])});
            if (i > 1 && j > 1 && query[i-1] == word[j-2] && query[i-2] == word[j-1])
                row[j] = std::min(row[j], rows[(i - 2) % 3][j-2] + 1);
            best = std::min(best, row[j]);
        }
        if (best > int(limit)) return miss;
    }
    const auto *row = rows[n % 3];
    const int edits = *std::min_element(row + n - limit, row + m + 1);
    return edits <= int(limit) ? edits : miss;
}

// Lower scores rank first. Never autocorrect a model number (HD600 vs HD650).
inline int wordCost(std::u16string_view term, const Text& field) {
    // Keep numeric runs intact even when several numbers occur in a name
    // (DT770 80 Ohm). In particular, "990 dt" should not select DT1990.
    if (digit(term.front())) {
        for (const auto& word : field.words) {
            const auto at = word.find(term);
            if (at == word.npos || (at && digit(word[at-1]))) continue;
            const auto end = at + term.size();
            if (end == word.size() || !digit(term.back()) || !digit(word[end])) return 0;
        }
        return -1;
    }
    // Joining must not change the relative order of HD600 and HD 600 variants.
    if (field.joined.find(term) != std::u16string::npos) return 0;
    if (term.size() < 4 || term.find_first_of(u"0123456789") != term.npos) return -1;
    int best = 3;
    for (const auto& word : field.words) {
        best = std::min(best, prefixDistance(term, word));
        if (term.size() >= 5 && word.size() > term.size())
            best = std::min(best, prefixDistance(term, std::u16string_view(word).substr(word.size()-term.size())));
        if (best == 1) break;
        // Also accept compact abbreviations such as "snhsr" for Sennheiser.
        if (term.front() == word.front() && word.size() <= 2 * term.size()) {
            size_t matched = 0;
            for (char16_t letter : word)
                if (letter == term[matched] && ++matched == term.size()) break;
            if (matched == term.size()) best = std::min(best, 2);
        }
    }
    return best == 3 ? -1 : 10 * best;
}

inline int score(const Text& query, const Entry& entry) {
    const auto& name = entry.name.joined;
    if (query.joined.empty() || name == query.joined) return 0;
    const auto pos = name.find(query.joined);
    if (pos != name.npos && (!pos || !digit(query.joined.front()) || !digit(name[pos-1])))
        return pos + query.joined.size() == name.size() ? 1 : 2;
    // Bound work on long text pasted into the search field.
    if (query.joined.size() > 256) return -1;

    int total = 3;
    for (const auto& term : query.words) {
        int cost = wordCost(term, entry.name);
        if (cost != 0) {
            const int detail = wordCost(term, entry.details);
            if (detail >= 0 && (cost < 0 || detail + 4 < cost)) cost = detail + 4;
        }
        if (cost < 0) return -1;
        total += cost;
    }
    return total;
}

inline std::vector<size_t> matches(const Index& index, const Text& query) {
    std::vector<std::pair<int, size_t>> ranked;
    for (size_t i = 0; i < index.size(); ++i) {
        const int cost = score(query, index[i]);
        if (cost >= 0) ranked.emplace_back(cost, i);
    }
    std::sort(ranked.begin(), ranked.end()); // Original order breaks ties, including saved profiles.
    std::vector<size_t> result;
    result.reserve(ranked.size());
    for (auto item : ranked) result.push_back(item.second);
    return result;
}

} // namespace heq::search
