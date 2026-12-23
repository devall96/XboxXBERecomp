// Where a widened frame puts each 2D piece of the game: one of the HUD goes to its own edge of the screen, a menu page
// stays together in the middle. Both renderers ask it for every draw, in the order the game draws.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace gpu {

class HudPlace {
public:
    struct Draw {
        // its vertices' range, in console pixels or 0..1 across the screen; lo > hi: unknown
        float lo, hi, top, bottom;
        bool writes_depth;
        bool picture;  // blended over the frame, with a texture of more than one texel
        bool frame = true;  // onto the frame itself, not a texture a later draw uses (a shadow, a blur)
        bool plain = false;  // blended over the frame in one see-through colour, without a picture
    };

    bool placed = false;  // a piece of the screen; else its vertices are positions in the world and the like
    float side = 0;       // -1 left, 1 right, 0 centred, 2 the full width as drawn
    float vside = 0;      // -1 top, 1 bottom, 0 neither
    float dx = 0, dy = 0;  // console pixels the piece moves toward its edges

    // w, h: the console's screen, its width and the height its picture uses.
    //
    // A HUD piece's side from its place on it: starting within 20% of the width from the left edge and staying in the
    // left 60% is a left piece, its mirror a right one, the full width stays as drawn (2), the rest is centred (0). A
    // piece inside one placed earlier this frame, in both x and y (a box's text and bars), follows that one; only HUD
    // sized pieces that write no depth carry others (not 3D, not half screen overlays).
    //
    // menu_sheets (GameInfo::menu_sheets): the game lays a see-through picture over the whole screen before it draws a
    // menu page, and never under its HUD. Each draw after it this frame is part of that page, which has many pieces
    // (corners, sides, fills, words) that only fit together where the console puts them: they all stay centred. Only
    // draws onto the frame itself can start a page. The
    // terminal's border around the page and the thin lines between its boxes come just before the sheet, after the HUD
    // and the plain sheet that darkens the game: those pieces are known by last frame's.
    //
    // A message over the game (Whiplash's Instant Message) has no such picture: it darkens the game with the plain
    // sheet and lays a plain see-through panel on it, wider than any box of the HUD, before anything else that is
    // blended. That panel starts a page too. The plain sheet alone does not: the red tint while a security camera sees
    // the player is one, with the HUD on top.
    void Choose(const Draw& d, float w, float h, unsigned hud_edge, bool menu_sheets) {
        placed = false;
        side = 0;
        vside = 0;
        dx = dy = 0;
        float lo = d.lo, hi = d.hi, top = d.top, bottom = d.bottom;
        if (lo > hi) return;
        // 2D programs take 0..1 across the screen (Whiplash: x * c95.z), pretransformed vertices pixels
        constexpr float kUnitSlack = 0.05f;
        bool unit = lo >= -kUnitSlack && hi <= 1 + kUnitSlack;
        if (unit) {
            lo *= w;
            hi *= w;
            top *= h;
            bottom *= h;
        }
        constexpr float kEdge = 1.0f;
        if (lo <= kEdge && hi >= w - kEdge) {
            side = 2;
            placed = true;
            // the screen and no more: a big thing in the world reaches past it
            bool screen = lo >= -kEdge && hi <= w + kEdge && std::fabs(top) <= kEdge && std::fabs(bottom - h) <= kEdge;
            if (menu_sheets && d.frame && screen && !d.writes_depth) {
                if (d.picture && !menu_) {
                    menu_ = true;
                    border_.swap(before_);
                }
                before_.clear();
                darkened_ = d.plain;
            }
            return;
        }
        // world positions and the like are no screen piece
        if (lo < -kEdge || hi > w + kEdge) return;
        placed = true;
        if (menu_) return;
        // a carrier is HUD sized: at most 55% of the width (a health box is half) and a quarter of the height (a screen
        // frame's side line is not)
        constexpr float kMaxCarrier = 0.55f, kMaxCarrierH = 0.25f;
        // the first blended 2D piece on the plain sheet: a message's panel, or the HUD (its money box is plain as well)
        if (darkened_ && unit && d.frame && !d.writes_depth && (d.plain || d.picture)) {
            darkened_ = false;
            if (d.plain && hi - lo > w * kMaxCarrier) {
                menu_ = true;
                return;
            }
        }
        if (menu_sheets && d.frame) {
            if (before_.size() == kMaxBorder) before_.erase(before_.begin());
            before_.push_back({lo, hi, top, bottom});
            for (const Box& b : last_border_)
                if (b.Same(before_.back())) return;
        }
        constexpr float kNearEdge = 0.2f, kHalfPlus = 0.6f, kSlack = 2.0f;
        if (lo < w * kNearEdge && hi < w * kHalfPlus) side = -1;
        else if (hi > w * (1 - kNearEdge) && lo > w * (1 - kHalfPlus)) side = 1;
        if (top < h * kNearEdge && bottom < h * kHalfPlus) vside = -1;
        else if (bottom > h * (1 - kNearEdge) && top > h * (1 - kHalfPlus)) vside = 1;
        // the move past the console's TV safe margin (its share hud_edge takes away, in console pixels), never closer
        // to the edge than kGap: a piece already near it (the title's frame and its label) stays on the screen
        constexpr float kMarginX = 32, kMarginY = 18, kGap = 6;
        float edge = hud_edge / 100.0f;
        auto move = [&](float margin, float distance) {
            return std::max(0.0f, std::min(margin * edge, distance - kGap));
        };
        if (side == -1) dx = move(kMarginX, lo);
        if (side == 1) dx = move(kMarginX, w - hi);
        if (vside == -1) dy = move(kMarginY, top);
        if (vside == 1) dy = move(kMarginY, h - bottom);
        // inside a box placed earlier this frame: its text and bars go where the box went
        // this frame's boxes, then last frame's: text drawn before its box finds the box where it was a frame ago
        bool inside = false;
        for (const auto* list : {&pieces_, &last_}) {
            for (const Piece& p : *list)
                if (lo >= p.lo - kSlack && hi <= p.hi + kSlack && top >= p.top - kSlack &&
                    bottom <= p.bottom + kSlack) {
                    side = p.side;
                    vside = p.vside;
                    dx = p.dx;
                    dy = p.dy;
                    inside = true;
                    break;
                }
            if (inside) break;
        }
        // a centred piece beside another on its row (a selector's arrows beside its word) moves up or down with it
        constexpr float kBeside = 16.0f;
        for (const auto* list : {&pieces_, &last_}) {
            if (inside || side != 0) break;
            for (const Piece& p : *list) {
                float overlap = std::min(bottom, p.bottom) - std::max(top, p.top);
                float shorter = std::min(bottom - top, p.bottom - p.top);
                float gap = std::max(p.lo - hi, lo - p.hi);
                if (p.side == 0 && shorter > 0 && overlap >= shorter * 0.5f && gap <= kBeside) {
                    vside = p.vside;
                    dy = p.dy;
                    inside = true;
                    break;
                }
            }
        }
        constexpr size_t kMaxPieces = 256;
        float hh = std::fabs(bottom - top);
        if ((side == 0 && vside == 0) || d.writes_depth || hi - lo > w * kMaxCarrier || hh > h * kMaxCarrierH)
            return;
        // a box drawn as border pieces: touching pieces on one side grow into the box they outline
        constexpr float kTouch = 4.0f;
        Piece piece{lo, hi, top, bottom, side, vside, dx, dy};
        for (auto it = pieces_.begin(); it != pieces_.end();) {
            bool touches = it->side == piece.side && it->vside == piece.vside && it->lo <= piece.hi + kTouch &&
                           piece.lo <= it->hi + kTouch &&
                           it->top <= piece.bottom + kTouch && piece.top <= it->bottom + kTouch;
            float merged = std::max(it->hi, piece.hi) - std::min(it->lo, piece.lo);
            float merged_h = std::max(it->bottom, piece.bottom) - std::min(it->top, piece.top);
            if (touches && merged <= w * kMaxCarrier && merged_h <= h * kMaxCarrierH) {
                piece = {std::min(it->lo, piece.lo), std::max(it->hi, piece.hi), std::min(it->top, piece.top),
                         std::max(it->bottom, piece.bottom), piece.side, piece.vside, std::min(it->dx, piece.dx),
                         std::min(it->dy, piece.dy)};
                it = pieces_.erase(it);
            } else {
                ++it;
            }
        }
        if (pieces_.size() < kMaxPieces) pieces_.push_back(piece);
    }

    void EndFrame() {
        last_.swap(pieces_);
        pieces_.clear();
        last_border_.swap(border_);
        border_.clear();
        before_.clear();
        menu_ = false;
        darkened_ = false;
    }

private:
    struct Piece {
        float lo, hi, top, bottom, side, vside, dx, dy;
    };
    struct Box {
        float lo, hi, top, bottom;
        bool Same(const Box& o) const {
            constexpr float kSame = 0.5f;
            return std::fabs(lo - o.lo) < kSame && std::fabs(hi - o.hi) < kSame && std::fabs(top - o.top) < kSame &&
                   std::fabs(bottom - o.bottom) < kSame;
        }
    };
    static constexpr size_t kMaxBorder = 32;  // Whiplash's has 13 pieces, and up to 5 lines
    std::vector<Piece> pieces_;  // this frame's pieces placed against an edge
    std::vector<Piece> last_;    // last frame's
    bool menu_ = false;          // a menu page is being drawn
    bool darkened_ = false;      // the plain sheet is down and nothing blended is on it yet
    std::vector<Box> before_;       // the pieces since the last draw over the whole screen
    std::vector<Box> border_;       // those before this frame's menu sheet
    std::vector<Box> last_border_;  // last frame's
};

}  // namespace gpu
