// TILT — a puzzle-platformer where you can't jump. You rotate gravity instead.
// Native C++17 + SDL3 (Metal on macOS, Direct3D 11/12 on Windows, Vulkan/OpenGL on Linux).
// MIT License — see LICENSE.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "audio.h"
#include "levels.h"

using namespace tilt;

// ---------------------------------------------------------------------------------------------
// Small math / color helpers
// ---------------------------------------------------------------------------------------------
struct V2 { float x, y; };
static inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
static inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
static inline V2 operator*(V2 a, float s) { return {a.x * s, a.y * s}; }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float easeOut(float t) { return 1 - (1 - t) * (1 - t); }
static inline float easeInOut(float t) { return t < 0.5f ? 2 * t * t : 1 - std::pow(-2 * t + 2, 2.f) / 2; }
constexpr float PI = 3.14159265f;

struct Col { float r, g, b, a; };
static inline Col rgb(uint32_t hex, float a = 1) { return {((hex >> 16) & 255) / 255.f, ((hex >> 8) & 255) / 255.f, (hex & 255) / 255.f, a}; }
static inline Col withA(Col c, float a) { c.a = a; return c; }
static inline Col mix(Col a, Col b, float t) { return {lerpf(a.r, b.r, t), lerpf(a.g, b.g, t), lerpf(a.b, b.b, t), lerpf(a.a, b.a, t)}; }

namespace pal {
const Col bgTop = rgb(0x070a1c), bgBot = rgb(0x1a0f33);
const Col wall = rgb(0x161d33), wallHi = rgb(0x232d4d);
const Col edge = rgb(0x3ee6ff), spike = rgb(0xff3b5c), gem = rgb(0xffd447);
const Col exitOn = rgb(0x4dffa6), exitOff = rgb(0x5a6385), pad = rgb(0xb46bff);
const Col crumble = rgb(0xd08a3c), player = rgb(0xeafcff), text = rgb(0xdfe8ff), dim = rgb(0x7f8bb3);
}

// ---------------------------------------------------------------------------------------------
// Batched geometry renderer (untextured triangles through SDL's GPU-backed renderer)
// ---------------------------------------------------------------------------------------------
struct Batch {
    SDL_Renderer* r = nullptr;
    std::vector<SDL_Vertex> v;
    SDL_BlendMode mode = SDL_BLENDMODE_BLEND;

    void setMode(SDL_BlendMode m) { if (m != mode) { flush(); mode = m; } }
    void flush() {
        if (v.empty()) return;
        SDL_SetRenderDrawBlendMode(r, mode);
        SDL_RenderGeometry(r, nullptr, v.data(), (int)v.size(), nullptr, 0);
        v.clear();
    }
    void vert(V2 p, Col c) { v.push_back(SDL_Vertex{{p.x, p.y}, {c.r, c.g, c.b, c.a}, {0, 0}}); }
    void tri(V2 a, V2 b, V2 c, Col ca, Col cb, Col cc) { vert(a, ca); vert(b, cb); vert(c, cc); }
    void tri(V2 a, V2 b, V2 c, Col col) { tri(a, b, c, col, col, col); }
    void quad(V2 a, V2 b, V2 c, V2 d, Col ca, Col cb, Col cc, Col cd) { tri(a, b, c, ca, cb, cc); tri(a, c, d, ca, cc, cd); }
    void quad(V2 a, V2 b, V2 c, V2 d, Col col) { quad(a, b, c, d, col, col, col, col); }
    void rect(float x, float y, float w, float h, Col c) { quad({x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, c); }
    void rectV(float x, float y, float w, float h, Col top, Col bot) { quad({x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, top, top, bot, bot); }
    void glow(V2 c, float radius, Col inner, int seg = 24) {
        Col outer = withA(inner, 0);
        for (int i = 0; i < seg; i++) {
            float a0 = i * 2 * PI / seg, a1 = (i + 1) * 2 * PI / seg;
            tri(c, {c.x + std::cos(a0) * radius, c.y + std::sin(a0) * radius}, {c.x + std::cos(a1) * radius, c.y + std::sin(a1) * radius}, inner, outer, outer);
        }
    }
    void disc(V2 c, float radius, Col col, int seg = 20) {
        for (int i = 0; i < seg; i++) {
            float a0 = i * 2 * PI / seg, a1 = (i + 1) * 2 * PI / seg;
            tri(c, {c.x + std::cos(a0) * radius, c.y + std::sin(a0) * radius}, {c.x + std::cos(a1) * radius, c.y + std::sin(a1) * radius}, col);
        }
    }
    void line(V2 a, V2 b, float w, Col col) {
        V2 d = b - a;
        float len = std::sqrt(d.x * d.x + d.y * d.y);
        if (len < 1e-4f) return;
        V2 n = {-d.y / len * w * 0.5f, d.x / len * w * 0.5f};
        quad(a + n, b + n, b - n, a - n, col);
    }
};

// ---------------------------------------------------------------------------------------------
// Text (SDL's built-in 8x8 debug font, scaled up for a crisp pixel look)
// ---------------------------------------------------------------------------------------------
static void drawText(SDL_Renderer* r, float x, float y, float scale, const std::string& s, Col c, bool shadow = true) {
    SDL_SetRenderScale(r, scale, scale);
    if (shadow) {
        SDL_SetRenderDrawColorFloat(r, 0, 0, 0, c.a * 0.6f);
        SDL_RenderDebugText(r, x / scale + 0.75f, y / scale + 0.75f, s.c_str());
    }
    SDL_SetRenderDrawColorFloat(r, c.r, c.g, c.b, c.a);
    SDL_RenderDebugText(r, x / scale, y / scale, s.c_str());
    SDL_SetRenderScale(r, 1, 1);
}
static float textW(const std::string& s, float scale) { return (float)s.size() * 8 * scale; }
static void drawTextC(SDL_Renderer* r, float cx, float y, float scale, const std::string& s, Col c) { drawText(r, cx - textW(s, scale) / 2, y, scale, s, c); }

// ---------------------------------------------------------------------------------------------
// Save data
// ---------------------------------------------------------------------------------------------
struct Save {
    int unlocked = 1;
    std::vector<int> best;
    std::string path;
    void load(size_t n) {
        best.assign(n, 0);
        char* p = SDL_GetPrefPath("p1e2r", "Tilt");
        if (p) { path = std::string(p) + "save.txt"; SDL_free(p); }
        std::ifstream f(path);
        std::string k;
        while (f >> k) {
            if (k == "unlocked") f >> unlocked;
            else if (k == "best") { size_t i; int m; f >> i >> m; if (i < n) best[i] = m; }
        }
        unlocked = std::max(1, std::min<int>(unlocked, (int)n));
    }
    void write() const {
        if (path.empty()) return;
        std::ofstream f(path);
        f << "unlocked " << unlocked << "\n";
        for (size_t i = 0; i < best.size(); i++) if (best[i]) f << "best " << i << " " << best[i] << "\n";
    }
};

// ---------------------------------------------------------------------------------------------
// Game
// ---------------------------------------------------------------------------------------------
struct Particle { V2 p, v; float life, max, size; Col c; float drag; };
struct Star { float x, y, z, tw; };

enum class Screen { Title, Select, Play, Clear, Ending };

struct Game {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    Batch B;
    Synth audio;
    bool audioOk = false;
    Save save;
    Screen screen = Screen::Title;
    float time = 0;
    int W = 1280, H = 800;
    std::vector<SDL_Gamepad*> pads;

    // Level state
    int levelIdx = 0;
    Level L;
    State cur;              // logical state (after the current animation finishes)
    std::vector<State> undo;
    int moves = 0, deaths = 0, par = 0;
    std::vector<int> parCache;

    // Animation
    std::vector<Step> path;
    size_t pathI = 0;
    float stepT = 0, stepDur = 0;
    int fallIdx = 0;
    V2 visFrom{}, visTo{}, vis{};
    int visG = 0;
    uint32_t visGems = 0, visBroken = 0;
    bool animating = false;
    float shiftHold = 0;     // pause before falling after a gravity shift (lets the camera turn)
    float deathTimer = -1, winTimer = -1;
    float squash = 0;        // landing squash
    float bonk = 0;
    int facing = 1;
    float camAngle = 0, camTarget = 0;
    V2 cam{};
    float shake = 0;
    std::vector<Particle> parts;
    std::vector<V2> trail;
    std::vector<Star> stars;
    std::string hintMsg;
    float hintTimer = 0;
    float levelIntro = 0;
    int menuSel = 0;
    bool clearedPar = false;

    // -----------------------------------------------------------------------------------------
    void init() {
        save.load(allLevels().size());
        parCache.assign(allLevels().size(), -1);
        uint32_t s = 99;
        auto rnd = [&]() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s % 100000) / 100000.f; };
        for (int i = 0; i < 260; i++) stars.push_back({rnd() * 2 - 1, rnd() * 2 - 1, 0.2f + rnd() * 0.8f, rnd() * 6.28f});
        audioOk = audio.open();
        menuSel = std::min<int>(save.unlocked - 1, (int)allLevels().size() - 1);
    }

    int parFor(int i) {
        if (parCache[i] < 0) {
            const Level& lv = allLevels()[i];
            State s = startState(lv);
            settle(lv, s);
            Solution sol = solve(lv, s);
            parCache[i] = sol.solvable ? (int)sol.moves.size() : 0;
        }
        return parCache[i];
    }

    static float thetaFor(int g) { return std::atan2((float)DX(g), (float)DY(g)); }
    void setVisG(int g, bool snap = false) {
        if (g == visG && !snap) return;
        float d = thetaFor(g) - thetaFor(visG);
        while (d > PI + 0.01f) d -= 2 * PI;
        while (d < -PI + 0.01f) d += 2 * PI;
        if (std::fabs(std::fabs(d) - PI) < 0.02f) d = (facing > 0 ? PI : -PI);
        visG = g;
        if (snap) { camTarget = camAngle = thetaFor(g); }
        else camTarget += d;
    }

    void loadLevel(int i) {
        levelIdx = i;
        L = allLevels()[i];
        cur = startState(L);
        settle(L, cur);
        undo.clear();
        moves = 0; deaths = 0;
        par = parFor(i);
        animating = false; path.clear();
        vis = visFrom = visTo = {(float)cur.x, (float)cur.y};
        visG = cur.g; setVisG(cur.g, true);
        visGems = cur.gems; visBroken = cur.broken;
        cam = {L.w / 2.f, L.h / 2.f};
        parts.clear(); trail.clear();
        deathTimer = winTimer = -1;
        levelIntro = 2.8f;
        hintMsg.clear();
        screen = Screen::Play;
        audio.setIntensity(i / (float)allLevels().size());
    }

    // -----------------------------------------------------------------------------------------
    void burst(V2 p, Col c, int n, float speed, float life, float size = 0.08f) {
        static uint32_t s = 1;
        auto rnd = [&]() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s % 100000) / 100000.f; };
        for (int i = 0; i < n; i++) {
            float a = rnd() * 2 * PI, sp = speed * (0.3f + rnd() * 0.7f);
            parts.push_back({p, {std::cos(a) * sp, std::sin(a) * sp}, life * (0.5f + rnd() * 0.5f), life, size * (0.6f + rnd() * 0.8f), c, 2.5f});
        }
    }

    void doAction(Action a) {
        if (animating || deathTimer >= 0 || winTimer >= 0) return;
        if (a == Action::WalkLeft) facing = -1;
        if (a == Action::WalkRight) facing = 1;
        State next = cur;
        std::vector<Step> p;
        Outcome o = apply(L, next, a, &p);
        if (o == Outcome::NoOp) {
            bonk = 1;
            audio.play(Sfx::Bonk);
            return;
        }
        undo.push_back(cur);
        moves++;
        hintMsg.clear();
        cur = next;
        path = std::move(p);
        pathI = 0;
        fallIdx = 0;
        animating = true;
        beginStep();
    }

    float panFor(V2 p) const { return clampf((p.x - cam.x) / (L.w * 0.5f + 1), -0.8f, 0.8f) * std::cos(camAngle); }

    void beginStep() {
        while (pathI < path.size()) {
            const Step& s = path[pathI];
            visFrom = vis;
            visTo = {(float)s.x, (float)s.y};
            stepT = 0;
            switch (s.kind) {
                case StepKind::Walk: stepDur = 0.10f; fallIdx = 0; audio.play(Sfx::Step, 1.f, panFor(visTo)); return;
                case StepKind::Fall: stepDur = std::max(0.028f, 0.085f * std::pow(0.86f, (float)fallIdx)); fallIdx++; return;
                case StepKind::Shift: {
                    int prev = visG;
                    setVisG(s.g);
                    audio.play(((prev + 2) & 3) == s.g ? Sfx::Flip : Sfx::Shift);
                    stepDur = 0.17f; fallIdx = 0;
                    return;
                }
                case StepKind::Pad:
                    setVisG(s.g);
                    audio.play(Sfx::Pad, 1.f, panFor(visTo));
                    burst(visTo + V2{0.5f, 0.5f}, pal::pad, 22, 4.f, 0.6f);
                    fallIdx = 0;
                    pathI++;
                    continue;
                case StepKind::Gem:
                    visGems |= (1u << s.extra);
                    audio.play(Sfx::Gem, 1.f, panFor(visTo));
                    burst(visTo + V2{0.5f, 0.5f}, pal::gem, 36, 5.f, 0.9f, 0.1f);
                    if (visGems == L.allGems()) {
                        burst(V2{L.ex + 0.5f, L.ey + 0.5f}, pal::exitOn, 40, 3.5f, 1.2f);
                        hintMsg = "The exit is open.";
                        hintTimer = 2.5f;
                    }
                    pathI++;
                    continue;
                case StepKind::Crumble: {
                    visBroken |= (1u << s.extra);
                    auto c = L.crumbles[s.extra];
                    audio.play(Sfx::Crack, 1.f, panFor({(float)c.first, (float)c.second}));
                    burst(V2{c.first + 0.5f, c.second + 0.5f}, pal::crumble, 26, 3.f, 0.9f, 0.12f);
                    pathI++;
                    continue;
                }
                case StepKind::Land:
                    squash = 1;
                    shake = std::min(0.25f, 0.04f + fallIdx * 0.02f);
                    audio.play(Sfx::Land, 1.f + std::min(fallIdx, 8) * 0.02f, panFor(vis));
                    burst(vis + V2{0.5f, 0.5f} + V2{(float)DX(visG), (float)DY(visG)} * 0.4f, withA(pal::edge, 0.8f), 10 + fallIdx * 2, 2.f, 0.4f, 0.05f);
                    fallIdx = 0;
                    pathI++;
                    continue;
                case StepKind::Die:
                    audio.play(Sfx::Die);
                    burst(vis + V2{0.5f, 0.5f}, pal::spike, 60, 7.f, 1.0f, 0.12f);
                    burst(vis + V2{0.5f, 0.5f}, pal::player, 30, 4.f, 0.8f, 0.08f);
                    shake = 0.5f;
                    deathTimer = 0.85f;
                    deaths++;
                    animating = false;
                    pathI = path.size();
                    return;
                case StepKind::Win:
                    audio.play(Sfx::Win);
                    burst(vis + V2{0.5f, 0.5f}, pal::exitOn, 90, 6.f, 1.4f, 0.1f);
                    winTimer = 1.2f;
                    animating = false;
                    pathI = path.size();
                    return;
                case StepKind::Bonk:
                    pathI++;
                    continue;
            }
        }
        animating = false;
        vis = {(float)cur.x, (float)cur.y};
        trail.clear();
    }

    void updateAnim(float dt) {
        if (!animating) return;
        stepT += dt;
        float t = clampf(stepT / stepDur, 0, 1);
        const Step& s = path[pathI];
        if (s.kind == StepKind::Walk) vis = {lerpf(visFrom.x, visTo.x, easeInOut(t)), lerpf(visFrom.y, visTo.y, easeInOut(t))};
        else if (s.kind == StepKind::Fall) {
            vis = {lerpf(visFrom.x, visTo.x, t), lerpf(visFrom.y, visTo.y, t)};
            if (trail.empty() || std::fabs(trail.back().x - vis.x) + std::fabs(trail.back().y - vis.y) > 0.15f) trail.push_back(vis);
            if (trail.size() > 18) trail.erase(trail.begin());
        }
        if (stepT >= stepDur) {
            vis = visTo;
            pathI++;
            beginStep();
            if (animating && pathI < path.size()) updateAnim(0);
        }
    }

    void undoMove() {
        if (animating || winTimer >= 0 || undo.empty()) return;
        cur = undo.back();
        undo.pop_back();
        moves = std::max(0, moves - 1);
        snapVis();
        deathTimer = -1;
        audio.play(Sfx::Undo);
    }
    void snapVis() {
        vis = {(float)cur.x, (float)cur.y};
        if (cur.g != visG) setVisG(cur.g);
        visGems = cur.gems;
        visBroken = cur.broken;
        trail.clear();
        animating = false;
        path.clear();
    }
    void restart() {
        int d = deaths;
        loadLevel(levelIdx);
        deaths = d;
        levelIntro = 0;
        audio.play(Sfx::Undo, 0.7f);
    }
    void hint() {
        if (animating || deathTimer >= 0 || winTimer >= 0) return;
        Solution sol = solve(L, cur);
        if (!sol.solvable) hintMsg = "No way out from here. Z to undo, R to restart.";
        else hintMsg = std::string("Next: ") + actionName(sol.moves[0]) + "   (" + std::to_string(sol.moves.size()) + " moves to go)";
        hintTimer = 4.f;
        audio.play(Sfx::UiMove);
    }

    // -----------------------------------------------------------------------------------------
    void update(float dt) {
        time += dt;
        SDL_GetRenderOutputSize(ren, &W, &H);
        for (auto& p : parts) {
            p.life -= dt;
            p.p = p.p + p.v * dt;
            p.v = p.v * std::exp(-p.drag * dt);
        }
        parts.erase(std::remove_if(parts.begin(), parts.end(), [](const Particle& p) { return p.life <= 0; }), parts.end());
        camAngle += (camTarget - camAngle) * (1 - std::exp(-dt * 11));
        shake = std::max(0.f, shake - dt * 1.6f);
        squash = std::max(0.f, squash - dt * 5);
        bonk = std::max(0.f, bonk - dt * 6);
        hintTimer = std::max(0.f, hintTimer - dt);
        levelIntro = std::max(0.f, levelIntro - dt);

        if (screen != Screen::Play) return;

        if (deathTimer >= 0) {
            deathTimer -= dt;
            if (deathTimer < 0) {
                cur = undo.back();
                undo.pop_back();
                moves = std::max(0, moves - 1);
                snapVis();
                audio.play(Sfx::Undo, 0.8f);
            }
        }
        if (winTimer >= 0) {
            winTimer -= dt;
            if (winTimer < 0) {
                clearedPar = moves <= par;
                int& b = save.best[levelIdx];
                if (b == 0 || moves < b) b = moves;
                save.unlocked = std::max(save.unlocked, std::min<int>(levelIdx + 2, (int)allLevels().size()));
                save.write();
                screen = (levelIdx + 1 >= (int)allLevels().size()) ? Screen::Ending : Screen::Clear;
                audio.play(Sfx::UiOk);
            }
        }
        updateAnim(dt);

        // Held direction keys/buttons repeat walking.
        if (!animating && deathTimer < 0 && winTimer < 0) {
            const bool* k = SDL_GetKeyboardState(nullptr);
            bool left = k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A];
            bool right = k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D];
            for (auto* p : pads) {
                left |= SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTX) < -16000;
                right |= SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTX) > 16000;
            }
            if (left != right) doAction(left ? Action::WalkLeft : Action::WalkRight);
        }

        // Camera follows a blend of level centre and player.
        V2 target = {lerpf(L.w / 2.f, vis.x + 0.5f, 0.15f), lerpf(L.h / 2.f, vis.y + 0.5f, 0.15f)};
        cam = cam + (target - cam) * (1 - std::exp(-dt * 4));
    }

    // -----------------------------------------------------------------------------------------
    // World -> screen transform (camera rotates so gravity always points down on screen)
    float scale = 48;
    V2 origin{};
    float cA = 1, sA = 0;
    V2 shakeOff{};
    V2 S(V2 w) const {
        float dx = w.x - cam.x, dy = w.y - cam.y;
        return {origin.x + shakeOff.x + (cA * dx - sA * dy) * scale, origin.y + shakeOff.y + (sA * dx + cA * dy) * scale};
    }
    V2 S(float x, float y) const { return S(V2{x, y}); }
    void wquad(float x, float y, float w, float h, Col c) { B.quad(S(x, y), S(x + w, y), S(x + w, y + h), S(x, y + h), c); }

    void drawBackground() {
        B.setMode(SDL_BLENDMODE_BLEND);
        B.rectV(0, 0, (float)W, (float)H, pal::bgTop, pal::bgBot);
        B.setMode(SDL_BLENDMODE_ADD);
        float R = (float)std::max(W, H);
        float a = camAngle * 0.35f + time * 0.01f;
        float ca = std::cos(a), sa = std::sin(a);
        for (auto& s : stars) {
            float x = s.x * R * 0.75f, y = s.y * R * 0.75f;
            V2 p = {W / 2.f + ca * x - sa * y, H / 2.f + sa * x + ca * y};
            float tw = 0.5f + 0.5f * std::sin(time * 1.7f + s.tw);
            float sz = 1.0f + s.z * 1.6f;
            B.rect(p.x - sz / 2, p.y - sz / 2, sz, sz, withA(rgb(0xa9c4ff), 0.25f + 0.5f * tw * s.z));
        }
        // Nebula blobs
        V2 c1 = {W * 0.25f + std::cos(time * 0.05f) * 60, H * 0.3f};
        V2 c2 = {W * 0.8f, H * 0.75f + std::sin(time * 0.07f) * 50};
        B.glow(c1, R * 0.45f, withA(rgb(0x3a1f7a), 0.35f), 40);
        B.glow(c2, R * 0.4f, withA(rgb(0x0d4a6b), 0.35f), 40);
    }

    bool isWall(int x, int y) const {
        char c = L.at(x, y);
        if (c == '#') return true;
        if (c == 'o') { int i = L.crumbleIndex(x, y); return !(visBroken & (1u << i)); }
        return false;
    }
    bool isWallReal(int x, int y) const { return L.at(x, y) == '#'; }

    void drawLevel() {
        // Fit the level for any 90-degree orientation, leaving room for the HUD.
        float fit = std::min((float)W, H * 0.84f) / (float)(std::max(L.w, L.h) + 1.0f);
        scale = std::min(fit, std::min(W, H) / 7.f);
        origin = {W / 2.f, H / 2.f + H * 0.02f};
        float sh = shake * scale * 0.4f;
        shakeOff = {std::sin(time * 91) * sh, std::cos(time * 77) * sh};
        cA = std::cos(camAngle); sA = std::sin(camAngle);

        // Interior backdrop
        B.setMode(SDL_BLENDMODE_BLEND);
        for (int y = 0; y < L.h; y++)
            for (int x = 0; x < L.w; x++)
                if (!isWallReal(x, y)) {
                    float n = 0.5f + 0.5f * std::sin(x * 1.3f + y * 0.7f + time * 0.6f);
                    wquad((float)x, (float)y, 1, 1, withA(rgb(0x0c1230), 0.55f + 0.1f * n));
                }
        // Grid dots
        for (int y = 0; y < L.h; y++)
            for (int x = 0; x < L.w; x++)
                if (!isWallReal(x, y)) {
                    V2 c = S(x + 0.5f, y + 0.5f);
                    float d = scale * 0.04f;
                    B.rect(c.x - d, c.y - d, 2 * d, 2 * d, withA(pal::dim, 0.18f));
                }
        // Walls (only those touching open space, plus a fade on the outer ones)
        for (int y = 0; y < L.h; y++)
            for (int x = 0; x < L.w; x++) {
                if (!isWallReal(x, y)) continue;
                bool exposed = false;
                for (int oy = -1; oy <= 1; oy++) for (int ox = -1; ox <= 1; ox++) if (!isWallReal(x + ox, y + oy) && L.at(x + ox, y + oy) != '#') {
                    if (x + ox >= 0 && y + oy >= 0 && x + ox < L.w && y + oy < L.h) exposed = true;
                }
                if (!exposed) continue;
                V2 a = S(x, y), b = S(x + 1, y), c = S(x + 1, y + 1), d = S(x, y + 1);
                B.quad(a, b, c, d, pal::wallHi, pal::wall, pal::wall, pal::wall);
                float i = 0.12f;
                B.quad(S(x + i, y + i), S(x + 1 - i, y + i), S(x + 1 - i, y + 1 - i), S(x + i, y + 1 - i), withA(rgb(0x1c2542), 1), withA(rgb(0x1c2542), 1), withA(rgb(0x121831), 1), withA(rgb(0x121831), 1));
            }
        // Neon edges on wall faces bordering open space
        B.setMode(SDL_BLENDMODE_ADD);
        float pulse = 0.75f + 0.25f * std::sin(time * 2.2f);
        for (int y = 0; y < L.h; y++)
            for (int x = 0; x < L.w; x++) {
                if (!isWallReal(x, y)) continue;
                for (int g = 0; g < 4; g++) {
                    int nx = x + DX(g), ny = y + DY(g);
                    if (nx < 0 || ny < 0 || nx >= L.w || ny >= L.h || isWallReal(nx, ny)) continue;
                    // the face of (x,y) facing direction g
                    V2 p0, p1, o;
                    if (g == 0) { p0 = {(float)x, y + 1.f}; p1 = {x + 1.f, y + 1.f}; }
                    else if (g == 2) { p0 = {(float)x, (float)y}; p1 = {x + 1.f, (float)y}; }
                    else if (g == 1) { p0 = {(float)x, (float)y}; p1 = {(float)x, y + 1.f}; }
                    else { p0 = {x + 1.f, (float)y}; p1 = {x + 1.f, y + 1.f}; }
                    o = V2{(float)DX(g), (float)DY(g)};
                    // Highlight the current floor face more strongly
                    bool floorFace = (nx == (int)std::round(vis.x) && ny == (int)std::round(vis.y) && ((g + 2) & 3) == visG);
                    Col ec = withA(pal::edge, (floorFace ? 1.f : 0.55f) * pulse);
                    B.line(S(p0), S(p1), std::max(1.5f, scale * 0.05f), ec);
                    B.quad(S(p0), S(p1), S(p1 + o * 0.35f), S(p0 + o * 0.35f), withA(pal::edge, 0.22f * pulse), withA(pal::edge, 0.22f * pulse), withA(pal::edge, 0), withA(pal::edge, 0));
                }
            }

        // Tiles
        for (int y = 0; y < L.h; y++)
            for (int x = 0; x < L.w; x++) {
                char c = L.at(x, y);
                V2 ctr = {x + 0.5f, y + 0.5f};
                if (c == '^') drawSpike(ctr, x * 7 + y * 3);
                else if (c == 'D' || c == 'L' || c == 'U' || c == 'R') drawPad(x, y, c == 'D' ? 0 : c == 'L' ? 1 : c == 'U' ? 2 : 3);
                else if (c == 'o' && isWall(x, y)) drawCrumble(x, y);
                else if (c == '*') {
                    int gi = L.gemIndex(x, y);
                    if (!(visGems & (1u << gi))) drawGem(ctr, gi);
                }
            }
        drawExit();
    }

    void drawSpike(V2 c, int seed) {
        B.setMode(SDL_BLENDMODE_ADD);
        float p = 0.6f + 0.4f * std::sin(time * 4 + seed);
        B.glow(S(c), scale * 0.75f, withA(pal::spike, 0.28f * p));
        B.setMode(SDL_BLENDMODE_BLEND);
        int n = 8;
        float rot = time * 0.4f + seed;
        for (int i = 0; i < n; i++) {
            float a = rot + i * 2 * PI / n, a0 = a - PI / n * 0.55f, a1 = a + PI / n * 0.55f;
            float ro = (i % 2 ? 0.36f : 0.46f), ri = 0.16f;
            V2 tip = c + V2{std::cos(a) * ro, std::sin(a) * ro};
            V2 b0 = c + V2{std::cos(a0) * ri, std::sin(a0) * ri};
            V2 b1 = c + V2{std::cos(a1) * ri, std::sin(a1) * ri};
            B.tri(S(tip), S(b0), S(b1), rgb(0xffb3c0), mix(pal::spike, rgb(0x5a0a1c), 0.3f), mix(pal::spike, rgb(0x5a0a1c), 0.3f));
        }
        B.disc(S(c), scale * 0.17f, rgb(0x2a0610));
        B.disc(S(c), scale * 0.09f, withA(pal::spike, 0.9f));
    }

    void drawGem(V2 c, int i) {
        float bob = std::sin(time * 2.4f + i) * 0.06f;
        V2 up = {-sA, -cA};  // world vector that maps to screen-up
        c = c + up * bob;
        B.setMode(SDL_BLENDMODE_ADD);
        B.glow(S(c), scale * 0.9f, withA(pal::gem, 0.35f + 0.1f * std::sin(time * 3 + i)));
        B.setMode(SDL_BLENDMODE_BLEND);
        V2 sc = S(c);
        float w = std::cos(time * 2.0f + i) * scale * 0.24f, h = scale * 0.34f;
        Col light = rgb(0xfff4b8), dark = rgb(0xc78a12);
        V2 top = {sc.x, sc.y - h}, bot = {sc.x, sc.y + h}, l = {sc.x - std::fabs(w), sc.y}, r = {sc.x + std::fabs(w), sc.y};
        bool front = w > 0;
        B.tri(top, l, sc, front ? light : pal::gem);
        B.tri(top, sc, r, front ? pal::gem : light);
        B.tri(bot, sc, l, front ? pal::gem : dark);
        B.tri(bot, r, sc, front ? dark : pal::gem);
        B.setMode(SDL_BLENDMODE_ADD);
        float tw = std::max(0.f, std::sin(time * 3.1f + i * 2.f));
        B.line({sc.x - scale * 0.3f * tw, sc.y - h * 0.5f}, {sc.x + scale * 0.3f * tw, sc.y - h * 0.5f}, 2, withA(rgb(0xffffff), 0.6f * tw));
    }

    void drawPad(int x, int y, int g) {
        V2 c = {x + 0.5f, y + 0.5f};
        B.setMode(SDL_BLENDMODE_BLEND);
        wquad(x + 0.06f, y + 0.06f, 0.88f, 0.88f, withA(rgb(0x2a1450), 0.85f));
        B.setMode(SDL_BLENDMODE_ADD);
        B.glow(S(c), scale * 0.8f, withA(pal::pad, 0.25f));
        V2 d = {(float)DX(g), (float)DY(g)}, r = {-d.y, d.x};
        for (int k = 0; k < 3; k++) {
            float t = std::fmod(time * 1.6f + k / 3.f, 1.f);
            float off = (t - 0.5f) * 0.7f;
            float a = std::sin(t * PI);
            V2 tip = c + d * (off + 0.16f), l = c + d * (off - 0.08f) + r * 0.26f, rr = c + d * (off - 0.08f) - r * 0.26f;
            B.line(S(l), S(tip), std::max(2.f, scale * 0.07f), withA(pal::pad, a));
            B.line(S(rr), S(tip), std::max(2.f, scale * 0.07f), withA(pal::pad, a));
        }
        B.setMode(SDL_BLENDMODE_BLEND);
        float i = 0.06f;
        V2 a0 = S(x + i, y + i), a1 = S(x + 1 - i, y + i), a2 = S(x + 1 - i, y + 1 - i), a3 = S(x + i, y + 1 - i);
        float lw = std::max(1.5f, scale * 0.03f);
        Col lc = withA(pal::pad, 0.8f);
        B.line(a0, a1, lw, lc); B.line(a1, a2, lw, lc); B.line(a2, a3, lw, lc); B.line(a3, a0, lw, lc);
    }

    void drawCrumble(int x, int y) {
        B.setMode(SDL_BLENDMODE_BLEND);
        float j = 0;
        // Wobble if the player is standing on it
        int fx = (int)std::round(vis.x) + DX(visG), fy = (int)std::round(vis.y) + DY(visG);
        if (fx == x && fy == y && !animating) j = std::sin(time * 40) * 0.015f;
        float i = 0.04f;
        V2 a = S(x + i + j, y + i), b = S(x + 1 - i + j, y + i), c = S(x + 1 - i + j, y + 1 - i), d = S(x + i + j, y + 1 - i);
        B.quad(a, b, c, d, rgb(0xe9a85c), pal::crumble, rgb(0x8a5320), pal::crumble);
        Col crack = rgb(0x3d2108);
        float lw = std::max(1.5f, scale * 0.04f);
        auto P = [&](float u, float v) { return S(x + u + j, y + v); };
        B.line(P(0.2f, 0.15f), P(0.45f, 0.5f), lw, crack);
        B.line(P(0.45f, 0.5f), P(0.35f, 0.85f), lw, crack);
        B.line(P(0.45f, 0.5f), P(0.8f, 0.4f), lw, crack);
        B.line(P(0.8f, 0.4f), P(0.9f, 0.7f), lw, crack);
    }

    void drawExit() {
        if (L.ex < 0) return;
        bool open = visGems == L.allGems();
        V2 c = {L.ex + 0.5f, L.ey + 0.5f};
        Col col = open ? pal::exitOn : pal::exitOff;
        B.setMode(SDL_BLENDMODE_ADD);
        if (open) {
            B.glow(S(c), scale * 1.6f, withA(pal::exitOn, 0.35f + 0.1f * std::sin(time * 3)));
            B.glow(S(c), scale * 0.5f, withA(rgb(0xffffff), 0.5f));
        } else B.glow(S(c), scale * 0.8f, withA(pal::exitOff, 0.2f));
        int seg = 10;
        for (int ring = 0; ring < 2; ring++) {
            float rr = ring ? 0.28f : 0.42f;
            float spin = (ring ? -1.f : 1.f) * time * (open ? 2.2f : 0.4f);
            for (int i = 0; i < seg; i++) {
                float a0 = spin + i * 2 * PI / seg, a1 = a0 + 2 * PI / seg * 0.6f;
                V2 p0 = c + V2{std::cos(a0) * rr, std::sin(a0) * rr}, p1 = c + V2{std::cos(a1) * rr, std::sin(a1) * rr};
                B.line(S(p0), S(p1), std::max(2.f, scale * 0.06f), withA(col, open ? 0.95f : 0.5f));
            }
        }
        if (!open) {
            // Lock pips: one per missing crystal
            int total = (int)L.gems.size(), have = popcount32(visGems);
            for (int i = 0; i < total; i++) {
                float a = -PI / 2 + i * 2 * PI / std::max(1, total);
                V2 p = c + V2{std::cos(a) * 0.12f, std::sin(a) * 0.12f};
                B.disc(S(p), scale * 0.05f, i < have ? pal::gem : withA(pal::exitOff, 0.7f), 10);
            }
        }
    }

    void drawPlayer() {
        if (deathTimer >= 0) return;
        if (winTimer >= 0) {
            float k = clampf(winTimer / 1.2f, 0, 1);
            if (k < 0.6f) return;
        }
        V2 wc = vis + V2{0.5f, 0.5f};
        // Bonk nudge in the facing direction
        V2 rgt = {(float)RX(visG), (float)RY(visG)};
        wc = wc + rgt * (std::sin(bonk * PI) * 0.08f * facing);
        V2 sc = S(wc);
        B.setMode(SDL_BLENDMODE_ADD);
        // Trail
        for (size_t i = 0; i < trail.size(); i++) {
            float a = (i + 1) / (float)(trail.size() + 1);
            V2 tp = S(trail[i] + V2{0.5f, 0.5f});
            float s = scale * 0.32f * a;
            B.rect(tp.x - s, tp.y - s, 2 * s, 2 * s, withA(pal::edge, 0.18f * a));
        }
        B.glow(sc, scale * 1.1f, withA(pal::edge, 0.3f));

        // Body in screen space (always upright relative to the camera)
        float falling = animating && pathI < path.size() && path[pathI].kind == StepKind::Fall ? 1.f : 0.f;
        float sq = squash * 0.22f;
        float sx = scale * 0.40f * (1 + sq - falling * 0.08f), sy = scale * 0.40f * (1 - sq + falling * 0.12f);
        float baseY = sc.y + (scale * 0.40f - sy);  // keep feet on the floor while squashing
        float cut = std::min(sx, sy) * 0.35f;
        B.setMode(SDL_BLENDMODE_BLEND);
        auto oct = [&](float cx, float cy, float hx, float hy, float k, Col top, Col bot) {
            V2 p[8] = {{cx - hx + k, cy - hy}, {cx + hx - k, cy - hy}, {cx + hx, cy - hy + k}, {cx + hx, cy + hy - k},
                       {cx + hx - k, cy + hy}, {cx - hx + k, cy + hy}, {cx - hx, cy + hy - k}, {cx - hx, cy - hy + k}};
            V2 m = {cx, cy};
            for (int i = 0; i < 8; i++) {
                V2 a = p[i], b = p[(i + 1) % 8];
                auto cc = [&](V2 q) { return mix(top, bot, clampf((q.y - (cy - hy)) / (2 * hy), 0, 1)); };
                B.tri(m, a, b, cc(m), cc(a), cc(b));
            }
        };
        oct(sc.x, baseY + scale * 0.03f, sx, sy, cut, withA(rgb(0x000000), 0.35f), withA(rgb(0x000000), 0.35f));
        oct(sc.x, baseY, sx, sy, cut, pal::player, rgb(0x8fdcf0));
        // Visor
        float vy = baseY - sy * 0.18f;
        float vx = sc.x + facing * sx * 0.14f;
        oct(vx, vy, sx * 0.62f, sy * 0.30f, sy * 0.12f, rgb(0x10203a), rgb(0x081428));
        // Eyes
        float blink = std::fmod(time, 3.7f) < 0.1f ? 0.2f : 1.f;
        B.setMode(SDL_BLENDMODE_ADD);
        for (int e = -1; e <= 1; e += 2) {
            float ex = vx + e * sx * 0.26f + facing * sx * 0.08f;
            float eh = sy * 0.13f * blink;
            B.rect(ex - sx * 0.07f, vy - eh, sx * 0.14f, eh * 2, rgb(0x5ff6ff));
            B.glow({ex, vy}, sx * 0.3f, withA(rgb(0x5ff6ff), 0.35f), 12);
        }
    }

    void drawParticles() {
        B.setMode(SDL_BLENDMODE_ADD);
        for (auto& p : parts) {
            float a = clampf(p.life / p.max, 0, 1);
            V2 s = S(p.p);
            float r = p.size * scale * (0.5f + 0.5f * a);
            B.quad({s.x, s.y - r}, {s.x + r, s.y}, {s.x, s.y + r}, {s.x - r, s.y}, withA(p.c, a));
        }
    }

    // Gravity compass: shows which world direction is "down" right now.
    void drawCompass(float cx, float cy, float r) {
        B.setMode(SDL_BLENDMODE_BLEND);
        B.disc({cx, cy}, r, withA(rgb(0x0b1030), 0.8f), 28);
        B.setMode(SDL_BLENDMODE_ADD);
        for (int i = 0; i < 28; i++) {
            float a0 = i * 2 * PI / 28, a1 = (i + 1) * 2 * PI / 28;
            B.line({cx + std::cos(a0) * r, cy + std::sin(a0) * r}, {cx + std::cos(a1) * r, cy + std::sin(a1) * r}, 1.5f, withA(pal::edge, 0.5f));
        }
        // The level's own frame, rotated with the camera: a tiny square
        float s = r * 0.42f;
        V2 q[4] = {{-s, -s}, {s, -s}, {s, s}, {-s, s}};
        for (int i = 0; i < 4; i++) {
            V2 a = q[i], b = q[(i + 1) % 4];
            V2 ra = {cx + cA * a.x - sA * a.y, cy + sA * a.x + cA * a.y}, rb = {cx + cA * b.x - sA * b.y, cy + sA * b.x + cA * b.y};
            B.line(ra, rb, 1.5f, withA(pal::dim, 0.8f));
        }
        // Arrow: gravity is always screen-down
        B.tri({cx, cy + r * 0.8f}, {cx - r * 0.28f, cy + r * 0.3f}, {cx + r * 0.28f, cy + r * 0.3f}, withA(pal::edge, 0.9f));
        B.line({cx, cy - r * 0.2f}, {cx, cy + r * 0.4f}, r * 0.14f, withA(pal::edge, 0.9f));
    }

    void drawHUD() {
        float ts = std::max(1.f, std::round(H / 420.f));
        float pad = 18 * ts / 2;
        B.flush();
        std::string lv = "LEVEL " + std::to_string(levelIdx + 1) + "/" + std::to_string(allLevels().size());
        drawText(ren, pad, pad, ts * 1.5f, lv, pal::dim);
        drawText(ren, pad, pad + 14 * ts, ts * 2, L.name, pal::text);
        std::string mv = "MOVES " + std::to_string(moves) + "   PAR " + std::to_string(par);
        drawText(ren, W - pad - textW(mv, ts * 1.5f), pad, ts * 1.5f, mv, moves <= par ? pal::text : rgb(0xffb08a));
        if (!L.gems.empty()) {
            std::string g = "CRYSTALS " + std::to_string(popcount32(visGems)) + "/" + std::to_string(L.gems.size());
            drawText(ren, W - pad - textW(g, ts * 1.5f), pad + 16 * ts, ts * 1.5f, g, pal::gem);
        }
        if (save.best[levelIdx]) {
            std::string b = "BEST " + std::to_string(save.best[levelIdx]);
            drawText(ren, W - pad - textW(b, ts * 1.5f), pad + (L.gems.empty() ? 16 : 32) * ts, ts * 1.5f, b, pal::dim);
        }
        drawCompass(W - pad - 26 * ts, H - pad - 40 * ts, 20 * ts);
        B.flush();
        std::string ctl = "<- -> WALK   Q/E SHIFT   W FLIP   Z UNDO   R RESTART   H HINT   ESC MENU";
        float cs = ts;
        if (textW(ctl, cs) > W - 2 * pad) cs = std::max(1.f, cs - 1);
        drawText(ren, pad, H - pad - 8 * cs, cs, ctl, withA(pal::dim, 0.85f));

        float a = clampf(levelIntro / 0.6f, 0, 1);
        if (levelIntro > 0) drawTextC(ren, W / 2.f, H * 0.80f, ts * 1.5f, L.hint, withA(pal::text, a));
        if (hintTimer > 0 && !hintMsg.empty()) drawTextC(ren, W / 2.f, H * 0.86f, ts * 1.5f, hintMsg, withA(pal::gem, clampf(hintTimer, 0, 1)));
        if (deaths > 0 && levelIntro <= 0) drawText(ren, pad, pad + 34 * ts, ts * 1.2f, "DEATHS " + std::to_string(deaths), withA(pal::spike, 0.8f));
    }

    // -----------------------------------------------------------------------------------------
    void drawTitle() {
        float ts = std::max(1.f, std::round(H / 420.f));
        // Spinning demo blocks behind the title
        B.setMode(SDL_BLENDMODE_ADD);
        float a = time * 0.4f;
        for (int i = 0; i < 4; i++) {
            float r = H * 0.22f, aa = a + i * PI / 2;
            V2 c = {W / 2.f + std::cos(aa) * r * 1.4f, H * 0.42f + std::sin(aa) * r};
            B.glow(c, H * 0.12f, withA(i % 2 ? pal::edge : pal::pad, 0.25f));
        }
        B.flush();
        float big = ts * 12;
        std::string t = "TILT";
        float tw = textW(t, big);
        drawText(ren, W / 2.f - tw / 2 + 4 * ts, H * 0.25f + 4 * ts, big, t, withA(pal::pad, 0.7f), false);
        drawText(ren, W / 2.f - tw / 2, H * 0.25f, big, t, pal::edge);
        std::string tag = "YOU CAN'T JUMP. TURN THE WORLD INSTEAD.";
        float tgs = ts * 2;
        while (tgs > 1 && textW(tag, tgs) > W * 0.86f) tgs -= 0.5f;
        drawTextC(ren, W / 2.f, H * 0.25f + big * 8 + 14 * ts, tgs, tag, pal::text);
        float blink = 0.5f + 0.5f * std::sin(time * 4);
        drawTextC(ren, W / 2.f, H * 0.68f, ts * 2, "PRESS ENTER", withA(pal::gem, 0.4f + 0.6f * blink));
        drawTextC(ren, W / 2.f, H * 0.68f + 24 * ts, ts * 1.2f, "F11 FULLSCREEN   M MUTE   ESC QUIT", pal::dim);
        drawTextC(ren, W / 2.f, H - 22 * ts, ts, "MIT LICENSE  -  P1E2R", withA(pal::dim, 0.6f));
    }

    void drawSelect() {
        float ts = std::max(1.f, std::round(H / 420.f));
        B.flush();
        drawTextC(ren, W / 2.f, H * 0.1f, ts * 3, "SELECT LEVEL", pal::text);
        int n = (int)allLevels().size(), cols = 4;
        int rows = (n + cols - 1) / cols;
        float cw = std::min(W * 0.2f, 230.f * ts / 2), ch = cw * 0.62f, gap = cw * 0.12f;
        float gx = W / 2.f - (cols * cw + (cols - 1) * gap) / 2, gy = H * 0.22f;
        for (int i = 0; i < n; i++) {
            int cx = i % cols, cy = i / cols;
            float x = gx + cx * (cw + gap), y = gy + cy * (ch + gap);
            bool locked = i >= save.unlocked, sel = i == menuSel;
            B.setMode(SDL_BLENDMODE_BLEND);
            B.rectV(x, y, cw, ch, withA(rgb(0x1a2244), locked ? 0.5f : 0.95f), withA(rgb(0x0e1430), locked ? 0.5f : 0.95f));
            Col bc = sel ? pal::edge : withA(pal::dim, 0.4f);
            float lw = sel ? 3.f : 1.5f;
            B.line({x, y}, {x + cw, y}, lw, bc); B.line({x + cw, y}, {x + cw, y + ch}, lw, bc);
            B.line({x + cw, y + ch}, {x, y + ch}, lw, bc); B.line({x, y + ch}, {x, y}, lw, bc);
            if (sel) { B.setMode(SDL_BLENDMODE_ADD); B.glow({x + cw / 2, y + ch / 2}, cw * 0.7f, withA(pal::edge, 0.18f)); }
            B.flush();
            std::string num = std::to_string(i + 1);
            drawText(ren, x + 10 * ts / 2 * 2, y + 8 * ts, ts * 3, num, locked ? withA(pal::dim, 0.5f) : pal::text);
            std::string nm = locked ? "LOCKED" : allLevels()[i].name;
            float ns = ts;
            while (ns > 1 && textW(nm, ns) > cw - 12) ns -= 0.5f;
            drawText(ren, x + 10 * ts, y + ch - 14 * ts, ns, nm, locked ? withA(pal::dim, 0.5f) : pal::dim);
            if (save.best[i]) {
                bool p = save.best[i] <= parFor(i);
                std::string b = p ? "* PAR" : std::to_string(save.best[i]);
                drawText(ren, x + cw - textW(b, ts * 1.3f) - 8 * ts, y + 8 * ts, ts * 1.3f, b, p ? pal::gem : pal::exitOn);
            }
        }
        (void)rows;
        drawTextC(ren, W / 2.f, H - 30 * ts, ts * 1.2f, "ARROWS CHOOSE   ENTER PLAY   ESC BACK", pal::dim);
    }

    void drawOverlay(const std::string& title, const std::vector<std::string>& lines, Col tc) {
        float ts = std::max(1.f, std::round(H / 420.f));
        B.setMode(SDL_BLENDMODE_BLEND);
        B.rect(0, 0, (float)W, (float)H, withA(rgb(0x05060f), 0.6f));
        float bw = std::min(W * 0.8f, 520.f * ts), bh = (90 + 18 * lines.size()) * ts;
        float bx = W / 2.f - bw / 2, by = H / 2.f - bh / 2;
        B.rectV(bx, by, bw, bh, withA(rgb(0x18204a), 0.96f), withA(rgb(0x0c1130), 0.96f));
        B.line({bx, by}, {bx + bw, by}, 3, tc);
        B.setMode(SDL_BLENDMODE_ADD);
        B.glow({W / 2.f, by}, bw * 0.5f, withA(tc, 0.15f));
        B.flush();
        drawTextC(ren, W / 2.f, by + 20 * ts, ts * 3.5f, title, tc);
        for (size_t i = 0; i < lines.size(); i++) drawTextC(ren, W / 2.f, by + 64 * ts + i * 18 * ts, ts * 1.5f, lines[i], i == lines.size() - 1 ? pal::dim : pal::text);
    }

    void render() {
        B.r = ren;
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        drawBackground();
        if (screen == Screen::Title) { drawTitle(); }
        else if (screen == Screen::Select) { drawSelect(); }
        else {
            drawLevel();
            drawPlayer();
            drawParticles();
            drawHUD();
            if (screen == Screen::Clear) {
                std::vector<std::string> ln = {"MOVES " + std::to_string(moves) + "  /  PAR " + std::to_string(par),
                                               clearedPar ? "* PAR ACHIEVED *" : "Beat par for a star: " + std::to_string(par) + " moves",
                                               "ENTER NEXT    R RETRY    ESC MENU"};
                drawOverlay("CLEAR", ln, clearedPar ? pal::gem : pal::exitOn);
            } else if (screen == Screen::Ending) {
                int stars = 0;
                for (size_t i = 0; i < allLevels().size(); i++) if (save.best[i] && save.best[i] <= parFor((int)i)) stars++;
                drawOverlay("YOU'RE OUT", {"WARDEN's spiral is behind you.", "Par stars: " + std::to_string(stars) + "/" + std::to_string(allLevels().size()),
                                           "ENTER LEVEL SELECT"}, pal::exitOn);
            }
        }
        B.flush();
        SDL_RenderPresent(ren);
    }

    // -----------------------------------------------------------------------------------------
    void key(SDL_Keycode k, bool repeat) {
        if (k == SDLK_F11) { bool fs = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN; SDL_SetWindowFullscreen(win, !fs); return; }
        if (k == SDLK_M) { audio.setMuted(!audio.muted()); return; }
        switch (screen) {
            case Screen::Title:
                if (k == SDLK_RETURN || k == SDLK_SPACE || k == SDLK_KP_ENTER) { screen = Screen::Select; audio.play(Sfx::UiOk); }
                else if (k == SDLK_ESCAPE) { SDL_Event q; q.type = SDL_EVENT_QUIT; SDL_PushEvent(&q); }
                break;
            case Screen::Select: {
                int n = (int)allLevels().size();
                int old = menuSel;
                if (k == SDLK_LEFT || k == SDLK_A) menuSel = std::max(0, menuSel - 1);
                if (k == SDLK_RIGHT || k == SDLK_D) menuSel = std::min(n - 1, menuSel + 1);
                if (k == SDLK_UP || k == SDLK_W) menuSel = std::max(0, menuSel - 4);
                if (k == SDLK_DOWN || k == SDLK_S) menuSel = std::min(n - 1, menuSel + 4);
                if (menuSel != old) audio.play(Sfx::UiMove);
                if ((k == SDLK_RETURN || k == SDLK_SPACE || k == SDLK_KP_ENTER)) {
                    if (menuSel < save.unlocked) { audio.play(Sfx::UiOk); loadLevel(menuSel); }
                    else audio.play(Sfx::Bonk);
                }
                if (k == SDLK_ESCAPE) screen = Screen::Title;
                break;
            }
            case Screen::Play:
                if (repeat && (k == SDLK_Q || k == SDLK_E || k == SDLK_W || k == SDLK_UP || k == SDLK_SPACE)) return;
                if (k == SDLK_Q) doAction(Action::ShiftLeft);
                else if (k == SDLK_E) doAction(Action::ShiftRight);
                else if (k == SDLK_W || k == SDLK_UP || k == SDLK_SPACE) doAction(Action::Flip);
                else if (k == SDLK_Z || k == SDLK_BACKSPACE) undoMove();
                else if (k == SDLK_R) restart();
                else if (k == SDLK_H) hint();
                else if (k == SDLK_ESCAPE) { screen = Screen::Select; menuSel = levelIdx; }
                break;
            case Screen::Clear:
                if (k == SDLK_RETURN || k == SDLK_SPACE || k == SDLK_KP_ENTER) loadLevel(levelIdx + 1);
                else if (k == SDLK_R) loadLevel(levelIdx);
                else if (k == SDLK_ESCAPE) { screen = Screen::Select; menuSel = std::min<int>(levelIdx + 1, (int)allLevels().size() - 1); }
                break;
            case Screen::Ending:
                if (k == SDLK_RETURN || k == SDLK_SPACE || k == SDLK_ESCAPE || k == SDLK_KP_ENTER) { screen = Screen::Select; menuSel = levelIdx; }
                break;
        }
    }

    void padButton(int b) {
        SDL_Keycode map = 0;
        switch (b) {
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: map = SDLK_Q; break;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: map = SDLK_E; break;
            case SDL_GAMEPAD_BUTTON_NORTH: map = SDLK_W; break;
            case SDL_GAMEPAD_BUTTON_SOUTH: map = screen == Screen::Play ? SDLK_W : SDLK_RETURN; break;
            case SDL_GAMEPAD_BUTTON_WEST: map = SDLK_Z; break;
            case SDL_GAMEPAD_BUTTON_EAST: map = screen == Screen::Play ? SDLK_H : SDLK_ESCAPE; break;
            case SDL_GAMEPAD_BUTTON_BACK: map = SDLK_R; break;
            case SDL_GAMEPAD_BUTTON_START: map = screen == Screen::Play ? SDLK_ESCAPE : SDLK_RETURN; break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: if (screen != Screen::Play) map = SDLK_LEFT; break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: if (screen != Screen::Play) map = SDLK_RIGHT; break;
            case SDL_GAMEPAD_BUTTON_DPAD_UP: map = screen == Screen::Play ? SDLK_W : SDLK_UP; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: if (screen != Screen::Play) map = SDLK_DOWN; break;
        }
        if (map) key(map, false);
    }
};

// Headless screenshot mode for testing:  tilt --shot out.bmp <level 1-N> [moves e.g. "WQ<>E"]
static int screenshotMode(Game& G, int argc, char** argv) {
    const char* out = argv[2];
    int lvl = argc > 3 ? std::atoi(argv[3]) : 0;
    std::string seq = argc > 4 ? argv[4] : "";
    if (lvl <= 0) { G.screen = Screen::Title; }
    else {
        G.loadLevel(std::min<int>(lvl, (int)allLevels().size()) - 1);
        G.levelIntro = 1.f;
        for (char c : seq) {
            Action a = c == '<' ? Action::WalkLeft : c == '>' ? Action::WalkRight : c == 'Q' ? Action::ShiftLeft : c == 'E' ? Action::ShiftRight : Action::Flip;
            G.doAction(a);
            for (int i = 0; i < 400 && (G.animating || G.deathTimer >= 0); i++) G.update(1 / 60.f);
        }
        if (seq == "S") G.screen = Screen::Select;
    }
    for (int i = 0; i < 90; i++) { G.update(1 / 60.f); G.render(); }
    SDL_Surface* s = SDL_RenderReadPixels(G.ren, nullptr);
    if (!s) { fprintf(stderr, "read pixels failed: %s\n", SDL_GetError()); return 1; }
    SDL_SaveBMP(s, out);
    SDL_DestroySurface(s);
    printf("saved %s\n", out);
    return 0;
}

// Self-test: plays every level with the solver's route through the real game loop and animation.
static int selfTest(Game& G) {
    int fails = 0;
    for (int i = 0; i < (int)allLevels().size(); i++) {
        G.loadLevel(i);
        Solution sol = solve(G.L, G.cur);
        for (Action a : sol.moves) {
            G.doAction(a);
            for (int f = 0; f < 600 && G.animating; f++) { G.update(1 / 60.f); G.render(); }
        }
        for (int f = 0; f < 200 && G.screen == Screen::Play; f++) { G.update(1 / 60.f); G.render(); }
        bool ok = G.screen == Screen::Clear || G.screen == Screen::Ending;
        printf("level %2d %-16s %s (moves %d, par %d)\n", i + 1, G.L.name.c_str(), ok ? "CLEARED" : "FAILED", G.moves, G.par);
        if (!ok) fails++;
    }
    return fails ? 1 : 0;
}

int main(int argc, char** argv) {
    bool shot = argc > 2 && std::strcmp(argv[1], "--shot") == 0;
    SDL_SetAppMetadata("Tilt", "1.0", "com.p1e2r.tilt");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError()); return 1; }
    }
    Game G;
    if (!SDL_CreateWindowAndRenderer("TILT", 1280, 800, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &G.win, &G.ren)) {
        fprintf(stderr, "window/renderer failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowMinimumSize(G.win, 640, 400);
    SDL_SetRenderVSync(G.ren, 1);
    printf("TILT renderer: %s\n", SDL_GetRendererName(G.ren));
    G.init();
    if (shot) { int r = screenshotMode(G, argc, argv); G.audio.close(); SDL_Quit(); return r; }
    if (argc > 1 && std::strcmp(argv[1], "--selftest") == 0) { int r = selfTest(G); G.audio.close(); SDL_Quit(); return r; }

    Uint64 last = SDL_GetTicksNS();
    bool running = true;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_EVENT_QUIT: running = false; break;
                case SDL_EVENT_KEY_DOWN: G.key(e.key.key, e.key.repeat); break;
                case SDL_EVENT_GAMEPAD_ADDED: if (SDL_Gamepad* p = SDL_OpenGamepad(e.gdevice.which)) G.pads.push_back(p); break;
                case SDL_EVENT_GAMEPAD_REMOVED:
                    for (size_t i = 0; i < G.pads.size(); i++)
                        if (SDL_GetGamepadID(G.pads[i]) == e.gdevice.which) { SDL_CloseGamepad(G.pads[i]); G.pads.erase(G.pads.begin() + i); break; }
                    break;
                case SDL_EVENT_GAMEPAD_BUTTON_DOWN: G.padButton(e.gbutton.button); break;
                default: break;
            }
        }
        Uint64 now = SDL_GetTicksNS();
        float dt = std::min(0.05f, (now - last) / 1e9f);
        last = now;
        G.update(dt);
        G.render();
    }
    G.save.write();
    G.audio.close();
    SDL_DestroyRenderer(G.ren);
    SDL_DestroyWindow(G.win);
    SDL_Quit();
    return 0;
}
