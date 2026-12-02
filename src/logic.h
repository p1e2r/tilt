// Tilt — core rules. Header-only, no SDL dependency, shared by the game and the solver test.
// MIT License — see LICENSE.
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace tilt {

inline int popcount32(uint32_t v) { int n = 0; while (v) { v &= v - 1; n++; } return n; }

// Gravity directions. 0 = down, 1 = left, 2 = up, 3 = right (world space, y grows downward).
inline int DX(int g) { static const int v[4] = {0, -1, 0, 1}; return v[g & 3]; }
inline int DY(int g) { static const int v[4] = {1, 0, -1, 0}; return v[g & 3]; }
// "Right" of the player when standing with gravity g (screen-right once the camera has rotated).
inline int RX(int g) { return DY(g); }
inline int RY(int g) { return -DX(g); }
// The wall on your right becomes the floor / the wall on your left / the ceiling.
inline int shiftRight(int g) { return (g + 3) & 3; }
inline int shiftLeft(int g) { return (g + 1) & 3; }
inline int shiftFlip(int g) { return (g + 2) & 3; }

enum class Action : uint8_t { WalkLeft, WalkRight, ShiftLeft, ShiftRight, Flip };
inline const char* actionName(Action a) {
    switch (a) {
        case Action::WalkLeft: return "walk left";
        case Action::WalkRight: return "walk right";
        case Action::ShiftLeft: return "shift left (Q)";
        case Action::ShiftRight: return "shift right (E)";
        case Action::Flip: return "flip (W)";
    }
    return "?";
}

// Tiles:  '#' wall   '.' / ' ' empty   'P' start   'X' exit   '*' crystal   '^' spike
//         'D' 'L' 'U' 'R' gravity pads (set gravity when entered)   'o' crumble block (breaks after you step off it)
struct Level {
    std::string name, hint;
    int w = 0, h = 0;
    std::vector<std::string> grid;
    int sx = 0, sy = 0, sg = 0;
    std::vector<std::pair<int, int>> gems;
    std::vector<std::pair<int, int>> crumbles;
    int ex = -1, ey = -1;

    char at(int x, int y) const {
        if (x < 0 || y < 0 || x >= w || y >= h) return '#';
        return grid[y][x];
    }
    int gemIndex(int x, int y) const {
        for (size_t i = 0; i < gems.size(); i++)
            if (gems[i].first == x && gems[i].second == y) return (int)i;
        return -1;
    }
    int crumbleIndex(int x, int y) const {
        for (size_t i = 0; i < crumbles.size(); i++)
            if (crumbles[i].first == x && crumbles[i].second == y) return (int)i;
        return -1;
    }
    uint32_t allGems() const { return gems.empty() ? 0u : ((1u << gems.size()) - 1u); }
};

inline Level parseLevel(const std::string& name, const std::string& hint, const std::vector<std::string>& rows, int startGravity = 0) {
    Level L;
    L.name = name;
    L.hint = hint;
    L.h = (int)rows.size();
    for (auto& r : rows) L.w = std::max<int>(L.w, (int)r.size());
    for (int y = 0; y < L.h; y++) {
        std::string r = rows[y];
        r.resize(L.w, '.');
        for (int x = 0; x < L.w; x++) {
            char c = r[x];
            if (c == ' ') c = '.';
            if (c == 'P') { L.sx = x; L.sy = y; c = '.'; }
            if (c == 'X') { L.ex = x; L.ey = y; }
            if (c == '*') { L.gems.push_back({x, y}); }
            if (c == 'o') { L.crumbles.push_back({x, y}); }
            r[x] = c;
        }
        L.grid.push_back(r);
    }
    L.sg = startGravity;
    return L;
}

struct State {
    int8_t x = 0, y = 0, g = 0;
    uint32_t gems = 0;      // collected crystal bitmask
    uint32_t broken = 0;    // broken crumble-block bitmask
    bool operator==(const State& o) const { return x == o.x && y == o.y && g == o.g && gems == o.gems && broken == o.broken; }
};
struct StateHash {
    size_t operator()(const State& s) const {
        uint64_t k = (uint64_t)(uint8_t)s.x | ((uint64_t)(uint8_t)s.y << 8) | ((uint64_t)(uint8_t)s.g << 16) | ((uint64_t)s.gems << 20);
        return std::hash<uint64_t>()(k) ^ (std::hash<uint32_t>()(s.broken) * 0x9E3779B97F4A7C15ull);
    }
};

inline State startState(const Level& L) {
    State s;
    s.x = (int8_t)L.sx; s.y = (int8_t)L.sy; s.g = (int8_t)L.sg;
    return s;
}

inline bool solid(const Level& L, const State& s, int x, int y) {
    char c = L.at(x, y);
    if (c == '#') return true;
    if (c == 'o') {
        int i = L.crumbleIndex(x, y);
        return !(s.broken & (1u << i));
    }
    return false;
}

enum class StepKind : uint8_t { Walk, Fall, Pad, Gem, Crumble, Land, Bonk, Shift, Die, Win };
struct Step {
    StepKind kind;
    int x, y, g;       // player position/gravity after this step
    int extra = 0;     // gem index / crumble index
};
enum class Outcome : uint8_t { Alive, Dead, Won, NoOp };

// Applies one action. Fills `path` (if non-null) with the step-by-step events for animation.
inline Outcome apply(const Level& L, State& s, Action a, std::vector<Step>* path = nullptr) {
    auto emit = [&](StepKind k, int extra = 0) { if (path) path->push_back({k, s.x, s.y, s.g, extra}); };

    // Which crumble block (if any) we were standing on before the action — it breaks once we leave it.
    int under = -1;
    {
        int fx = s.x + DX(s.g), fy = s.y + DY(s.g);
        if (L.at(fx, fy) == 'o' && solid(L, s, fx, fy)) under = L.crumbleIndex(fx, fy);
    }
    auto breakUnder = [&]() {
        if (under >= 0) { s.broken |= (1u << under); emit(StepKind::Crumble, under); under = -1; }
    };

    // Enter a tile: returns Dead / Won / Alive.
    auto enter = [&]() -> Outcome {
        char c = L.at(s.x, s.y);
        if (c == '^') { emit(StepKind::Die); return Outcome::Dead; }
        if (c == '*') {
            int i = L.gemIndex(s.x, s.y);
            if (!(s.gems & (1u << i))) { s.gems |= (1u << i); emit(StepKind::Gem, i); }
        }
        if (c == 'X' && s.gems == L.allGems()) { emit(StepKind::Win); return Outcome::Won; }
        int pad = -1;
        if (c == 'D') pad = 0; else if (c == 'L') pad = 1; else if (c == 'U') pad = 2; else if (c == 'R') pad = 3;
        if (pad >= 0 && pad != s.g) { s.g = (int8_t)pad; emit(StepKind::Pad); }
        return Outcome::Alive;
    };

    auto fall = [&]() -> Outcome {
        int steps = 0;
        bool moved = false;
        while (true) {
            int nx = s.x + DX(s.g), ny = s.y + DY(s.g);
            if (solid(L, s, nx, ny)) break;
            if (!moved) breakUnder();
            moved = true;
            s.x = (int8_t)nx; s.y = (int8_t)ny;
            emit(StepKind::Fall);
            Outcome o = enter();
            if (o != Outcome::Alive) return o;
            if (++steps > 512) { emit(StepKind::Die); return Outcome::Dead; }  // endless pad loop
        }
        if (moved) emit(StepKind::Land);
        return Outcome::Alive;
    };

    switch (a) {
        case Action::WalkLeft:
        case Action::WalkRight: {
            int sign = (a == Action::WalkRight) ? 1 : -1;
            int nx = s.x + RX(s.g) * sign, ny = s.y + RY(s.g) * sign;
            if (solid(L, s, nx, ny)) { emit(StepKind::Bonk); return Outcome::NoOp; }
            breakUnder();
            s.x = (int8_t)nx; s.y = (int8_t)ny;
            emit(StepKind::Walk);
            Outcome o = enter();
            if (o != Outcome::Alive) return o;
            return fall();
        }
        case Action::ShiftLeft:
        case Action::ShiftRight:
        case Action::Flip: {
            s.g = (int8_t)(a == Action::ShiftLeft ? shiftLeft(s.g) : a == Action::ShiftRight ? shiftRight(s.g) : shiftFlip(s.g));
            emit(StepKind::Shift);
            return fall();
        }
    }
    return Outcome::NoOp;
}

struct Solution {
    bool solvable = false;
    std::vector<Action> moves;
    size_t explored = 0;
};

// Breadth-first search for the shortest action sequence from `from`.
inline Solution solve(const Level& L, State from, size_t limit = 2000000) {
    Solution out;
    // The start position may be mid-air; settle it first (game does the same on level load).
    std::unordered_map<State, std::pair<State, Action>, StateHash> parent;
    std::deque<State> q;
    q.push_back(from);
    parent[from] = {from, Action::WalkLeft};
    const Action acts[5] = {Action::WalkLeft, Action::WalkRight, Action::ShiftLeft, Action::ShiftRight, Action::Flip};
    while (!q.empty()) {
        State cur = q.front();
        q.pop_front();
        if (++out.explored > limit) break;
        for (Action a : acts) {
            State n = cur;
            Outcome o = apply(L, n, a);
            if (o == Outcome::Dead || o == Outcome::NoOp) continue;
            if (o == Outcome::Won) {
                out.solvable = true;
                out.moves.push_back(a);
                State back = cur;
                while (!(back == from)) {
                    auto& p = parent[back];
                    out.moves.push_back(p.second);
                    back = p.first;
                }
                std::reverse(out.moves.begin(), out.moves.end());
                return out;
            }
            if (parent.count(n)) continue;
            parent[n] = {cur, a};
            q.push_back(n);
        }
    }
    return out;
}

// Settle a fresh start state (fall to the floor without counting a move).
inline Outcome settle(const Level& L, State& s, std::vector<Step>* path = nullptr) {
    // Reuse apply's fall by faking a zero shift: shift then shift back is not equivalent, so inline it.
    while (true) {
        int nx = s.x + DX(s.g), ny = s.y + DY(s.g);
        if (solid(L, s, nx, ny)) return Outcome::Alive;
        s.x = (int8_t)nx; s.y = (int8_t)ny;
        if (path) path->push_back({StepKind::Fall, s.x, s.y, s.g, 0});
        if (L.at(s.x, s.y) == '^') return Outcome::Dead;
    }
}

}  // namespace tilt
