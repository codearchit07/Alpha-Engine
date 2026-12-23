#pragma once
// =============================================================================
// view/TextWrap.h  —  shared word-wrap helper
// =============================================================================
// Neither TextView nor Button ever checked their label against the width of
// the view drawing it — Font::drawText() just draws the whole string at full
// size starting from a computed x, so a label wider than its view (a weapon
// name in a narrow slot button, a long settings row label) draws straight
// past the view's edge and into whatever's next to it.
//
// wrapTextToLines() breaks `text` into however many lines are needed so that
// none of them measure wider than `maxWidth` in `f`. Greedy word-wrap first
// (break at spaces); if a single word is still wider than maxWidth on its
// own (a long unspaced label, e.g. "Shotgun" in a 76dp slot), it hard-breaks
// that word character by character so the line still fits — nothing is ever
// allowed to overflow, it always wraps instead.
// =============================================================================

#include <vector>
#include <string>
#include <sstream>
#include "core/FontRenderer.h"

inline std::vector<std::string> wrapTextToLines(Font* f, const std::string& text, float maxWidth) {
    std::vector<std::string> lines;
    if (!f || text.empty()) return lines;
    if (maxWidth <= 0.f || f->measureWidth(text.c_str()) <= maxWidth) {
        lines.push_back(text);
        return lines;
    }

    // Splits `word` itself across as many lines as it needs; returns the
    // last (still-open) piece so the caller can keep appending to it.
    auto hardBreak = [&](const std::string& word) -> std::string {
        std::string piece;
        for (char c : word) {
            std::string test = piece + c;
            if (!piece.empty() && f->measureWidth(test.c_str()) > maxWidth) {
                lines.push_back(piece);
                piece.assign(1, c);
            } else {
                piece = test;
            }
        }
        return piece;
    };

    std::istringstream iss(text);
    std::string word, current;
    while (iss >> word) {
        std::string candidate = current.empty() ? word : current + " " + word;
        if (f->measureWidth(candidate.c_str()) <= maxWidth) {
            current = candidate;
            continue;
        }
        if (!current.empty()) { lines.push_back(current); current.clear(); }
        current = (f->measureWidth(word.c_str()) <= maxWidth) ? word : hardBreak(word);
    }
    if (!current.empty()) lines.push_back(current);
    if (lines.empty()) lines.push_back(text);   // shouldn't happen, but never return nothing
    return lines;
}
