#pragma once
// Platform-independent grammar. Only Import.mm needs PDFKit, Vision and Foundation.
#include "../audio/DSP.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef __OBJC__
#import "../app/Localization.h"
#endif

namespace heqimport {
using std::string;

// Only application messages go through the localization table. Keep the
// grammar, imported metadata and user-provided comments in their original form.
template <size_t N>
inline string importText(const char (&literal)[N]) {
#ifdef __OBJC__
    const char *key = literal;
    return [OT(@(key)) UTF8String] ?: key;
#else
    return literal;
#endif
}
struct Band {
    int type = 0;
    double hz = 0, db = 0, q = 0;
    bool enabled = true;
    int channel = 0;
    string note;
};
struct Profile {
    string name, source, author, link, note, warning, details, identifier, license, attribution;
    double preamp = 0;
    std::vector<Band> bands;
};

[[noreturn]] inline void fail(const string &message) { throw std::invalid_argument(message); }
inline void check(const Profile &p) {
    if (p.bands.size() > 32) fail(importText("Профиль содержит больше 32 полос."));
    auto range = [](double x, double lo, double hi) { return std::isfinite(x) && lo <= x && x <= hi; };
    if (!range(p.preamp, -40, 12)) fail(importText("Предусиление должно быть от −40 до +12 дБ."));
    int i = 0;
    for (const Band &b : p.bands) {
        const auto prefix = importText("Полоса ") + std::to_string(++i) + ". ";
        if (b.type < 0 || b.type > 5 || b.channel < 0 || b.channel > 2)
            fail(prefix + importText("Неизвестный тип фильтра или канал."));
        if (!range(b.hz, 5, 22000)) fail(prefix + importText("Допустимая частота 5–22000 Гц."));
        if (!range(b.db, -24, 24)) fail(prefix + importText("Допустимое усиление от −24 до +24 дБ."));
        if (!range(b.q, 0.1, 20)) fail(prefix + importText("Допустимая добротность Q от 0,1 до 20."));
    }
}
inline string trim(const string &s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    return first == string::npos ? string{} : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}
inline void replace(string &s, const string &from, const string &to) {
    for (size_t i = 0; (i = s.find(from, i)) != string::npos; i += to.size()) s.replace(i, from.size(), to);
}
inline string normalize(string s) {
    for (auto c : {"−", "–", "‐", "‑", "﹣"}) replace(s, c, "-");
    for (auto c : {"\u00a0", "\u2009", "\u202f", "\t"}) replace(s, c, " ");
    replace(s, "\ufeff", "");
    replace(s, "\r\n", "\n");
    replace(s, "\r", "\n");
    return s;
}
inline string packed(const string &s) {
    string out;
    for (char c : s) if (c != ' ' && c != '\t')
        out += (c >= 'a' && c <= 'z') ? char(c - 'a' + 'A') : c;
    return out;
}
inline double number(string s) {
    std::replace(s.begin(), s.end(), ',', '.');
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    double n;
    if (!(in >> n) || !in.eof() || !std::isfinite(n)) fail(importText("Некорректное число «") + s + importText("»."));
    return n;
}
inline std::vector<string> lines(const string &s) {
    std::istringstream in(normalize(s));
    std::vector<string> out;
    string row;
    while (std::getline(in, row)) {
        if (row.size() > 4096 || out.size() >= 20000) fail(importText("Слишком длинная строка или слишком много строк."));
        out.push_back(trim(row));
    }
    return out;
}
inline void warn(Profile &p, const string &warning) {
    if (!p.warning.empty()) p.warning += " ";
    p.warning += warning;
}

// Squiglink's eqShareFiltersToV2Ascii writes disabled,type,hz,q,gain.
// The shelf frequencies are already centres (LSC/HSC in the APO export).
inline Profile squiglinkFilters(const string &text) {
    if (text.compare(0, 3, "v2;") != 0)
        fail(importText("Нужна ссылка Squiglink с фильтрами версии v2. Скопируйте её заново через Equalizer → Copy URL."));
    static const std::regex row(R"(([01]),([012]),([0-9]+),([0-9]+(?:\.[0-9]+)?),([+-]?[0-9]+(?:\.[0-9]+)?))");
    Profile p;
    p.source = "Squiglink";
    size_t start = 3;
    while (start < text.size()) {
        const auto end = text.find(';', start);
        const auto line = text.substr(start, end - start);
        std::smatch m;
        if (line.size() > 96 || !std::regex_match(line, m, row))
            fail(importText("Повреждена строка фильтра Squiglink. Скопируйте ссылку заново."));
        Band b;
        b.enabled = m[1] == "0";
        b.type = m[2].str()[0] - '0';
        b.hz = number(m[3]);
        b.q = number(m[4]);
        b.db = number(m[5]);
        // Empty editor slots are serialized too. A configured 0 dB band is valid.
        if (b.hz != 0 || b.q != 0 || b.db != 0) p.bands.push_back(b);
        if (end == string::npos) break;
        start = end + 1;
        if (start == text.size()) fail(importText("Неполная строка фильтра Squiglink."));
    }
    if (p.bands.empty()) fail(importText("В ссылке нет заполненных полос. Добавьте их в Equalizer и нажмите Copy URL."));
    check(p);
    EQConfig eq{};
    for (const auto &b : p.bands) eq.bands[eq.count++] = {b.type, b.hz, b.db, b.q, b.enabled, b.channel};
    p.preamp = autoPreamp(eq);
    // Allow only the numerical noise of the filter response at the lower bound.
    if (p.preamp < -40 - 1e-6) fail(importText("Для запаса по уровню нужно предусиление ниже −40 дБ. Уменьшите усиление полос в Squiglink."));
    p.preamp = std::max(-40.0, p.preamp);
    warn(p, importText("В ссылке Squiglink нет Preamp. Overtone рассчитал запас по включённым полосам."));
    return p;
}

// PDFKit supplies individual glyphs, Vision supplies text fragments. Normalize
// both to a top-to-bottom page with y at the vertical centre of each fragment.
struct Token { double left, right, y, h; string text; };
inline string layout(std::vector<Token> &tokens) {
    std::sort(tokens.begin(), tokens.end(), [](const Token &a, const Token &b) { return a.y < b.y; });
    string page;
    double bandwidthX = 0;
    for (auto it = tokens.begin(); it != tokens.end();) {
        auto end = it + 1;
        while (end != tokens.end() && end->y - it->y < 0.46 * std::min(end->h, it->h)) ++end;
        std::sort(it, end, [](const Token &a, const Token &b) { return a.left < b.left; });
        string dense;
        std::vector<double> x;
        for (auto word = it; word != end; ++word) {
            if (word != it) {
                double gap = word->left - (word-1)->right;
                if (gap > 0.105 * word->h) page += ' ';
            }
            page += word->text;
            const auto fragment = packed(word->text);
            x.insert(x.end(), fragment.size(), word->left);
            dense += fragment;
        }
        // On sheets with both Q and BW/S, a missing Q must not cause the
        // bandwidth or a neighbouring statistic to slide into its place.
        auto q = dense.find("Q-FACTOR"), bw = dense.find("BW"), db = dense.find("DB");
        if (q != string::npos && bw != string::npos && x[bw] - x[q] > 2 * it->h)
            bandwidthX = x[bw];
        if (bandwidthX && dense.rfind("BAND", 0) == 0 && db != string::npos &&
            db + 2 < x.size() && x[db + 2] >= bandwidthX)
            fail(importText("Пустой столбец Q. Полоса не импортирована, проверьте таблицу."));
        page += '\n';
        it = end;
    }
    return page;
}

// Keep Band numbers in source order. An annotation on one line often refers
// to an entirely different band. The last column (BW or S) is never used as Q.
inline Profile table(const string &text) {
    static const std::regex title(R"(^(?:EQ\s*setting[s]?\s*for|Headphone\s*Equalization)\s*(.+)$)", std::regex::icase);
    static const std::regex comment(R"(ADJUST\s*GAIN\s*OF\s*BAND\s*([0-9]{1,2})\s*(?:TO|OT)\s*PREFERENCE\s*\(([^)]{1,250})\))", std::regex::icase);
    static const std::regex pre(R"((?:PREAMP(?:GAIN)?|PRE-GAINTOAVOIDCLIPPING):?)");
    static const std::regex gain(R"((?:^|BW|BW/S|Q-FACTOR|PREAMPGAIN:)([+-]?[0-9]{1,3}(?:[.,][0-9]{1,6})?)DB)");
    static const std::regex row(R"(^BAND([0-9]{1,2})(PEAK|LOW_?SHELF|HIGH_?SHELF|LOW_?PASS|HIGH_?PASS|NOTCH)([0-9]{1,5}(?:[.,][0-9]{1,5})?)HZ([+-]?[0-9]{1,3}(?:[.,][0-9]{1,6})?)DB$)");
    static const std::regex index(R"(^BAND([0-9]{1,2})$)");
    auto input = lines(text);
    Profile p;
    bool hasPreamp = false, gap = false;
    std::vector<std::pair<int,string>> notes;
    int expected = 1;
    for (size_t i = 0; i < input.size(); ++i) {
        const string &line = input[i];
        const string dense = packed(line);
        if (dense.empty()) continue;
        std::smatch m;
        if (std::regex_match(line, m, title)) p.name = trim(m[1]);
        if (std::regex_search(line, m, comment)) notes.emplace_back(int(number(m[1])), trim(m[2]));
        if (std::regex_search(dense, m, pre)) {
            string part = m.suffix().str();
            for (size_t j = i; j < input.size() && j <= i + 4; ++j) {
                if (j != i) part = packed(input[j]);
                if (part.find("BAND") != string::npos) break;
                if (std::regex_search(part, m, gain)) {
                    if (hasPreamp) fail(importText("Найдено несколько значений предусиления на одной странице."));
                    p.preamp = number(m[1]);
                    hasPreamp = true;
                    break;
                }
            }
        }
        if (dense.rfind("BAND", 0) != 0 || dense.rfind("BANDWIDTH", 0) == 0) continue;
        if (std::regex_match(dense, m, index)) {
            if (int(number(m[1])) != expected++) fail(importText("Нарушена нумерация полос."));
            gap = true;
            continue;
        }
        const string problem = importText("Не удалось однозначно прочитать полосу ") + std::to_string(expected) +
            importText(". Проверьте тип, частоту, усиление и Q в исходнике.");
        size_t db = dense.find("DB");
        if (gap || db == string::npos) fail(problem);
        const string head = dense.substr(0, db + 2);
        if (!std::regex_match(head, m, row) || int(number(m[1])) != expected++) fail(problem);
        Band b;
        string type = m[2];
        replace(type, "_", "");
        b.type = type == "PEAK" ? 0 : type == "LOWSHELF" ? 1 : type == "HIGHSHELF" ? 2 :
                 type == "LOWPASS" ? 3 : type == "HIGHPASS" ? 4 : 5;
        b.hz = number(m[3]);
        b.db = number(m[4]);
        size_t k = 0, count = 0;
        while (k < line.size() && count < db + 2) if (line[k++] != ' ') ++count;
        string tail = trim(line.substr(k));
        if (tail.empty()) fail(problem);
        b.q = number(tail.substr(0, tail.find(' ')));
        p.bands.push_back(b);
        if (p.bands.size() > 32) fail(importText("Профиль содержит больше 32 полос."));
    }
    if (p.bands.empty()) fail(importText("В таблице не найдено ни одной полной полосы."));
    if (!hasPreamp) fail(importText("Не найдено предусиление. Сверьте его с PDF и вставьте настройки в формате APO."));
    for (auto &n : notes)
        if (n.first > 0 && size_t(n.first) <= p.bands.size()) p.bands[n.first-1].note = n.second;
    if (text.find("oratory1990") != string::npos) p.author = "oratory1990";
    check(p);
    return p;
}

inline Profile apo(const string &text) {
    // Parse a complete command or reject it. In particular Include, Copy,
    // GraphicEQ and expressions must never silently yield a partial EQ.
    static const std::regex pre(R"(^PREAMP:([-+0-9.,Ee]+)DB$)");
    static const std::regex filter(R"(^FILTER[0-9]{0,5}:(ON|OFF)(PK|PEQ|MODAL|LSC?|HSC?|LPQ?|HPQ?|NO)FC([-+0-9.,Ee]+)HZ(?:GAIN([-+0-9.,Ee]+)DB)?(?:Q([-+0-9.,Ee]+))?$)");
    Profile p;
    int channel = 0, lineNo = 0;
    bool hasPreamp = false, adjusted = false;
    for (const string &line : lines(text)) {
        ++lineNo;
        if (line.empty()) continue;
        if (line[0] == '#') {
            const auto colon = line.find(':');
            if (colon == string::npos) continue;
            const auto key = packed(line.substr(1, colon-1));
            const auto value = trim(line.substr(colon+1));
            if (key == "NAME") p.name = value;
            if (key == "DETAILS") p.details = value;
            if (key == "ID") p.identifier = value;
            if (key == "LICENSE") p.license = value;
            if (key == "ATTRIBUTION") p.attribution = value;
            if (key == "AUTHOR") p.author = value;
            if (key == "LINK") p.link = value;
            if (key == "SOURCE") p.source = value;
            if (key == "NOTE") p.note = value;
            if (key == "WARNING") p.warning = value;
            if (key == "BANDNOTE" && !p.bands.empty()) p.bands.back().note = value;
            continue;
        }
        const auto prefix = importText("Строка ") + std::to_string(lineNo) + ". ";
        const auto cmd = packed(line);
        if (cmd.size() > 256) fail(prefix + importText("Слишком длинная команда."));
        if (cmd == "CHANNEL:ALL" || cmd == "CHANNEL:L" || cmd == "CHANNEL:R" ||
            cmd == "CHANNEL:LR" || cmd == "CHANNEL:RL") {
            channel = cmd == "CHANNEL:L" ? 1 : cmd == "CHANNEL:R" ? 2 : 0;
            continue;
        }
        std::smatch m;
        if (std::regex_match(cmd, m, pre)) {
            if (hasPreamp || channel != 0) fail(prefix + importText("Допустим один общий Preamp."));
            p.preamp = number(m[1]);
            hasPreamp = true;
            continue;
        }
        if (!std::regex_match(cmd, m, filter))
            fail(prefix + importText("Неизвестная команда или формат фильтра. Поддерживаются Preamp, Channel и Filter с Fc в Гц и Q."));
        Band b;
        b.enabled = m[1] == "ON";
        b.channel = channel;
        const string code = m[2];
        b.type = code == "NO" ? 5 : code[0] == 'L' ? (code[1] == 'S' ? 1 : 3) :
                 code[0] == 'H' ? (code[1] == 'S' ? 2 : 4) : 0;
        b.hz = number(m[3]);
        if (m[4].matched) b.db = number(m[4]);
        else if (b.type <= 2) fail(prefix + importText("Отсутствует Gain."));
        if (m[5].matched) b.q = number(m[5]);
        else if (code == "HP" || code == "LP") b.q = std::sqrt(0.5);
        else fail(prefix + importText("Укажите добротность Q явно."));
        if (code == "LS" || code == "HS") {
            // Equalizer APO's LS/HS take the corner frequency with explicit Q.
            // Convert to the centre (LSC/HSC) used in the editor.
            const double a = std::pow(10.0, b.db / 40.0);
            const double invSlope = 1 + (1/(b.q*b.q) - 2)/(a + 1/a);
            b.hz *= std::pow(10.0, (b.type == 1 ? 1 : -1) * std::abs(b.db) * invSlope / 80);
            adjusted = true;
        }
        p.bands.push_back(b);
        if (p.bands.size() > 32) fail(importText("Профиль содержит больше 32 полос."));
    }
    if (!hasPreamp && p.bands.empty()) fail(importText("Не найдено ни одной команды Equalizer APO."));
    if (!hasPreamp) warn(p, importText("В файле нет Preamp. Установлено 0 дБ, проверьте запас по уровню."));
    if (adjusted) warn(p, importText("Частоты LS/HS пересчитаны из угловых в центральные LSC/HSC."));
    check(p);
    return p;
}
inline string exportAPO(const Profile &p) {
    check(p);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(12);
    auto annotation = [&](const string &key, string value) {
        if (value.empty()) return;
        for (char &c : value) if (static_cast<unsigned char>(c) < 32) c = ' ';
        replace(value, "\u2028", " "); replace(value, "\u2029", " ");
        out << "# " << key << ": " << value << '\n';
    };
    annotation("Name", p.name);
    annotation("Details", p.details);
    annotation("ID", p.identifier);
    annotation("Author", p.author);
    annotation("Link", p.link);
    annotation("Source", p.source);
    if (p.source.find("OPRA") != string::npos) {
        annotation("License", "CC BY-SA 4.0 https://creativecommons.org/licenses/by-sa/4.0/");
        annotation("Attribution", "Adapted from OPRA by Overtone, possibly edited. https://github.com/opra-project/OPRA");
    } else {
        annotation("License", p.license);
        annotation("Attribution", p.attribution);
    }
    annotation("Note", p.note);
    annotation("Warning", p.warning);
    out << "Preamp: " << p.preamp << " dB\n";
    const char *types[] = {"PK", "LSC", "HSC", "LPQ", "HPQ", "NO"};
    const char *channels[] = {"ALL", "L", "R"};
    int channel = 0, i = 0;
    for (const auto &b : p.bands) {
        if (b.channel != channel) {
            channel = b.channel;
            out << "Channel: " << channels[channel] << '\n';
        }
        out << "Filter " << ++i << ": " << (b.enabled ? "ON " : "OFF ") << types[b.type]
            << " Fc " << b.hz << " Hz";
        if (b.type <= 2 || b.db != 0) out << " Gain " << b.db << " dB";
        out << " Q " << b.q << '\n';
        annotation("Band note", b.note);
    }
    if (channel) out << "Channel: ALL\n";
    return out.str();
}
} // namespace heqimport
