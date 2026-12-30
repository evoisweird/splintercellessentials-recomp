#include <sstream>
#include <bit>
// Splinter Cell Essentials: load the user's own module and run the translated code.
#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"
#include "psprecomp/common.hpp"
#include "base/vcs_profile.hpp"
#include "base/vcs_config.hpp"
#include "base/ge_gpu_backend.hpp"
#include "base/display_window.hpp"
#include "base/audio_output.hpp"
#include "movies.hpp"
#include "settings.hpp"
#include "gl_renderer.hpp"
#include <cmath>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <chrono>
#include <cstdio>
#include <unordered_map>
#include <thread>
#include <fstream>
#include <unistd.h>
#include <vector>
namespace psprecomp { void register_generated_functions(Runtime &); }
// The translated code of the game's camera; each unit covers 16 KB of the program from 0x08804000.
namespace psprecomp { void recomp_unit_0030(Runtime &, AllegrexContext &); void recomp_unit_0106(Runtime &, AllegrexContext &); void recomp_unit_0117(Runtime &, AllegrexContext &); void recomp_unit_0015(Runtime &, AllegrexContext &); void recomp_unit_0050(Runtime &, AllegrexContext &); void recomp_unit_0051(Runtime &, AllegrexContext &); void recomp_unit_0182(Runtime &, AllegrexContext &); void recomp_unit_0185(Runtime &, AllegrexContext &); }
namespace vcs { void sce_install(psprecomp::Runtime &); extern bool (*sce_swap_is_free)(psprecomp::Runtime &);
    extern std::uint64_t (*sce_frame_period)(); extern bool (*sce_is_frame_delay)(const psprecomp::AllegrexContext &); std::uint64_t sce_guest_time_us(); bool sce_net_joined(); }
namespace vcs { std::string sce_format_public(psprecomp::Runtime &, psprecomp::AllegrexContext &, unsigned); }
namespace vcs { bool display_window_needs_restart(); }   // sdl_window.cpp
namespace {
using psprecomp::Runtime; using psprecomp::AllegrexContext;
template <unsigned Format, bool Newline> void guest_print(Runtime &rt, AllegrexContext &ctx) {
    const auto text = vcs::sce_format_public(rt, ctx, Format);
    // Printed every poll for a sound file that isn't on the disc image.
    if (text.rfind("Polling Open", 0) != 0) std::cerr << "[game] " << text << (Newline ? "\n" : "");
    ctx.set_gpr(2, 0u); ctx.pc = ctx.gpr[31];
}
// Debug aid (SCE_CHECK_ABI=1): report the first calls that fail to preserve s0-s7/fp.
struct Saved { std::uint32_t pc, ra, sp, s[9]; };
std::vector<Saved> saved; int reports = 0;
void abi_pre(Runtime &, AllegrexContext &c, std::uint32_t pc, std::uint32_t depth) {
    if (saved.size() <= depth) saved.resize(depth + 64u);
    auto &v = saved[depth]; v.pc = pc; v.ra = c.gpr[31]; v.sp = c.gpr[29];
    for (int i = 0; i < 8; ++i) v.s[i] = c.gpr[16 + i]; v.s[8] = c.gpr[30];
}
void abi_post(Runtime &, AllegrexContext &c, std::uint32_t pc, std::uint32_t depth) {
    const auto &v = saved[depth];
    if (v.pc != pc || c.pc != v.ra || reports > 12) return;
    for (int i = 0; i < 9; ++i) { const auto now = i < 8 ? c.gpr[16 + i] : c.gpr[30];
        if (now != v.s[i] || c.gpr[29] != v.sp) { ++reports;
            std::cerr << "[abi] depth=" << depth << " fn=" << psprecomp::hex32(pc) << " caller=" << psprecomp::hex32(v.ra) << " s" << i
                      << " " << psprecomp::hex32(v.s[i]) << " -> " << psprecomp::hex32(now) << " sp " << psprecomp::hex32(v.sp) << " -> " << psprecomp::hex32(c.gpr[29]) << "\n"; return; } }
}
}
namespace {
// SCE_CALLS=FIRST-LAST: count calls per function from second FIRST to second LAST, then print them.
std::unordered_map<std::uint32_t, std::uint64_t> call_counts; double call_from = 0, call_to = 0;
const auto started = std::chrono::steady_clock::now();
void count_call(Runtime &, AllegrexContext &, std::uint32_t pc, std::uint32_t) {
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (t < call_from || call_to <= 0) return;
    if (t <= call_to) { ++call_counts[pc]; return; }
    call_to = 0;
    for (const auto &[f, n] : call_counts) std::cerr << "[calls] " << n << " " << psprecomp::hex32(f) << "\n";
}
// SCE_ZONE=1: camera position and world zone whenever a camera view is rendered.
void show_zone(Runtime &rt, AllegrexContext &ctx, std::uint32_t pc, std::uint32_t) {
    auto &m = rt.memory();
    static unsigned nodes = 0, leaves = 0, sky = 0, sky_front = 0; static std::string detail;
    if (pc == 0x089FE3D8u) { ++leaves; return; }
    if (pc == 0x089FF540u) { // ProcessNode(state, node)
        ++nodes;
        const auto scene = m.load32(ctx.gpr[4]), model = m.load32(ctx.gpr[4] + 12u);
        const auto node = m.load32(model + 116u) + ctx.gpr[5] * 96u, surf = m.load32(model + 180u) + m.load32(node + 28u) * 80u;
        const auto g = [&](std::uint32_t a) { return std::bit_cast<float>(m.load32(a)); };
        static const bool portals = std::getenv("SCE_PORTALS") != nullptr;
        if (portals && (m.load32(surf + 4u) & 0x04000000u) != 0u && detail.size() < 6000u) {
            const float d = g(node) * g(scene + 400u) + g(node + 4u) * g(scene + 404u) + g(node + 8u) * g(scene + 408u) - g(node + 12u);
            std::ostringstream o; o << "\n   portal " << ctx.gpr[5] << " d=" << d << " n=" << g(node) << ',' << g(node + 4u) << ',' << g(node + 8u) << " sphere=" << g(node + 48u) << ',' << g(node + 52u) << ',' << g(node + 56u) << ',' << g(node + 60u)
              << " zones=" << int(m.load8(node + 72u)) << ',' << int(m.load8(node + 73u)) << " verts=" << int(m.load8(node + 74u)) << " nf=" << int(m.load8(node + 75u)) << " actor=" << psprecomp::hex32(m.load32(surf + 32u));
            detail += o.str();
        }
        if (!portals && (m.load32(surf + 4u) & 0x80u) != 0u) {
            ++sky; const float d = g(node) * g(scene + 400u) + g(node + 4u) * g(scene + 404u) + g(node + 8u) * g(scene + 408u) - g(node + 12u);
            if (d > 0) ++sky_front;
            std::ostringstream o; o << " {" << ctx.gpr[5] << " d=" << d << " flags=" << std::hex << m.load32(surf + 4u) << std::dec << " n=" << g(node) << ',' << g(node + 4u) << ',' << g(node + 8u)
              << " sphere=" << g(node + 48u) << ',' << g(node + 52u) << ',' << g(node + 56u) << ',' << g(node + 60u) << " zones=" << int(m.load8(node + 72u)) << ',' << int(m.load8(node + 73u)) << '}';
            if (detail.size() < 1500u) detail += o.str();
        }
        return;
    }
    if (pc == 0x08A0096Cu) { std::cerr << "[sky] nodes=" << nodes << " leaves=" << leaves << " sky=" << sky << " front=" << sky_front << " list=" << psprecomp::hex32(m.load32(ctx.gpr[4] + 836u)) << detail << "\n"; nodes = leaves = sky = sky_front = 0; detail.clear(); return; }
    if (pc != 0x089F41ECu) return;
    const auto n = ctx.gpr[4];
    const auto f = [&](std::uint32_t o) { return std::bit_cast<float>(m.load32(n + o)); };
    std::cerr << "[zone] zone=" << m.load32(n + 524u) << " camera=" << f(400u) << ' ' << f(404u) << ' ' << f(408u) << ' ' << f(412u) << "\n";
}
// SCE_WALL=x0,x1: log player-sized checks against the level's walls that start with x in that range.
float wall_x0 = 0, wall_x1 = 0;
void show_wall(Runtime &rt, AllegrexContext &ctx, std::uint32_t pc, std::uint32_t from) {
    static std::uint32_t pending = 0; static std::string line; static int shown = 0;
    auto &m = rt.memory();
    const auto g = [&](std::uint32_t a) { return std::bit_cast<float>(m.load32(a)); };
    const auto v = [&](std::uint32_t a) { std::ostringstream o; o << g(a) << ',' << g(a + 4u) << ',' << g(a + 8u); return o.str(); };
    if (pending != 0u && (pc == 0x08A4FE84u || pc == 0x089BA9BCu)) {
        if (shown++ < 3000) std::cerr << line << " -> time=" << g(pending + 52u) << " normal=" << v(pending + 32u) << "\n";
        pending = 0u;
    }
    if (pc == 0x089BA9BCu) { // ULevel::MoveActor(this, actor, delta, ...)
        const float x = g(ctx.gpr[5] + 0u); (void)x;
        return;
    }
    if (pc != 0x08A4FE84u) return;
    const auto start = ctx.gpr[8], end = ctx.gpr[7], extent = ctx.gpr[9];
    if (g(start) < wall_x0 || g(start) > wall_x1) return;
    if (g(extent) != 35.0f || (g(start) == g(end) && g(start + 4u) == g(end + 4u))) return;
    std::ostringstream o; o << "[wall] from=" << psprecomp::hex32(from) << " model=" << psprecomp::hex32(ctx.gpr[4]) << " owner=" << psprecomp::hex32(ctx.gpr[6])
        << " start=" << v(start) << " end=" << v(end) << " extent=" << v(extent) << " flags=" << psprecomp::hex32(ctx.gpr[10]);
    line = o.str(); pending = ctx.gpr[5];
}
// SCE_PAWN=1: the player's physics mode, position, speed and acceleration before every physics step (missions).
void show_pawn(Runtime &rt, AllegrexContext &ctx, std::uint32_t pc, std::uint32_t) {
    auto &m = rt.memory(); const auto p = ctx.gpr[4];
    if (pc != 0x089E24C8u || p != m.load32(0x08B14DC4u)) return;
    const auto v = [&](std::uint32_t a) { std::ostringstream o; for (int i = 0; i < 3; ++i) o << (i ? "," : "") << std::bit_cast<float>(m.load32(p + a + i * 4u)); return o.str(); };
    std::cerr << "[pawn] dt=" << ctx.fpr[12] << " physics=" << int(m.load8(p + 847u)) << " at=" << v(432u) << " speed=" << v(464u) << " push=" << v(480u) << "\n";
}
// SCE_COUNT=1: calls per rendered view of the functions that draw the level's walls.
void count_walls(Runtime &, AllegrexContext &ctx, std::uint32_t pc, std::uint32_t) {
    static const std::pair<std::uint32_t, const char *> names[] = {{0x089FF540u, "ProcessNode"}, {0x089FE3D8u, "ProcessLeaf"}, {0x08A77464u, "RenderBspSurface"},
        {0x08A7736Cu, "RenderBSPNodeList"}, {0x08957B8Cu, "DrawBSPSurfaces"}, {0x0895882Cu, "Unfogged"}, {0x0895AAB8u, "RawPass"}, {0x0895AD2Cu, "Fogged"}, {0x08A00A2Cu, "OpaqueNormal"}, {0x089FC3ECu, "RenderActor"}};
    static unsigned n[10]{}, view = 0;
    for (unsigned i = 0; i < 10; ++i) if (names[i].first == pc) ++n[i];
    if (pc != 0x089F41ECu) return;
    if (++view % 40 == 0) { std::cerr << "[count] view=" << view; for (unsigned i = 0; i < 10; ++i) std::cerr << ' ' << names[i].second << '=' << n[i]; std::cerr << "\n"; }
    for (auto &x : n) x = 0;
}
// SCE_WATCH=1: once a second print where the game is, with likely return addresses from its stack.
void watch(Runtime *rt) {
    for (int tick = 1;; ++tick) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const auto &c = rt->cpu(); const auto sp = c.gpr[29];
        std::string line = "[watch] t=" + std::to_string(tick) + " pc=" + psprecomp::hex32(c.pc) + " ra=" + psprecomp::hex32(c.gpr[31]) + " stack:";
        int shown = 0;
        for (std::uint32_t a = sp; shown < 9 && a < sp + 0x1800u && rt->memory().contains(a, 4u); a += 4u) {
            const auto w = rt->memory().load32(a);
            if (w >= 0x08804000u && w < 0x08AF9DB0u && (w & 3u) == 0u && w > 0x08804008u) {
                const auto op = rt->memory().load32(w - 8u) >> 26u;
                if (op == 3u || (op == 0u && (rt->memory().load32(w - 8u) & 63u) == 9u)) { line += " " + psprecomp::hex32(w); ++shown; }
            }
        }
        // SCE_PEEK=ADDR,ADDR...: also show these words as numbers and floats.
        if (const char *p = std::getenv("SCE_PEEK")) for (char *e = nullptr; *p; p = *e ? e + 1 : e) {
            const auto a = static_cast<std::uint32_t>(std::strtoul(p, &e, 16)); if (e == p) break;
            const auto v = rt->memory().contains(a, 4u) ? rt->memory().load32(a) : 0u;
            line += " [" + std::to_string(v) + " " + std::to_string(std::bit_cast<float>(v)) + "]";
        }
        std::cerr << line + "\n";
    }
}
}
namespace {
// The disc's launcher (SYSDIR/BOOT.BIN) and the two programs pass one record to each other in
// EDRAM behind the first frame buffer. Each program unloads itself when the player moves on;
// the launcher then starts whichever program the record asks for. Here the record travels
// through a file and the other program is started with exec.
constexpr std::uint32_t kRecord = 0x04044000u, kRecordSize = 0x848C0u, kSave = kRecord + 9244u;
constexpr std::uint32_t kLineLength = kRecord + 12u, kLine = kRecord + 16u, kMenuProgram = kRecord + 0x848B4u, kUfl = kRecord + 0x848BDu;
#ifdef SCE_MENU
constexpr bool kThisIsMenu = true;
constexpr const char *kProgram = "SPLINTERCELL_M.PRX";
constexpr std::uint32_t kTurnForSam = 0x088CD534u, kTurnForOther = 0x088CF46Cu;   // EPlayerCam::UpdateRotationForSam/Other
constexpr auto kTurnForOtherCode = &psprecomp::recomp_unit_0050;
constexpr std::uint32_t kPerspective = 0x08AE857Cu, kMainViews[2]{0x089AF580u, 0x089AF84Cu};     // FPerspectiveMatrix; where UGameEngine::Draw makes its cameras
constexpr auto kPerspectiveCode = &psprecomp::recomp_unit_0185;
constexpr std::uint32_t kLogf = 0x08864E94u, kLogfType = 0x08864F2Cu, kRecovery = 0x08B1A7C0u;
constexpr std::uint32_t kClock = 0x0887D72Cu, kClockValue = 0x08B20250u, kLoopClock = 0x08806444u;   // appSeconds, the time it returns, where MainLoop reads it once per frame
constexpr std::uint32_t kFrameDelay = 0x0880649Cu, kTick = 0x089AE874u;                              // MainLoop's wait, UGameEngine::Tick
constexpr std::uint32_t kClockStep = 0x08842128u, kWaited = 0x08B1A7B0u;                             // appSecondsTick, seconds MainLoop has waited for this frame
#else
constexpr bool kThisIsMenu = false;
constexpr const char *kProgram = "SPLINTERCELL.PRX";
constexpr std::uint32_t kTurnForSam = 0x088CDF28u, kTurnForOther = 0x088D0030u;
constexpr auto kTurnForOtherCode = &psprecomp::recomp_unit_0051;
constexpr std::uint32_t kPerspective = 0x08ADDB18u, kMainViews[2]{0x089ADB68u, 0x089ADE34u};
constexpr auto kPerspectiveCode = &psprecomp::recomp_unit_0182;
constexpr std::uint32_t kLogf = 0x08865A9Cu, kLogfType = 0x08865B34u, kRecovery = 0x08B0F388u;
constexpr std::uint32_t kClock = 0x0887EAF4u, kClockValue = 0x08B17C7Cu, kLoopClock = 0x08805D9Cu;
constexpr std::uint32_t kFrameDelay = 0x08805EE0u, kTick = 0x089AD11Cu;
#endif
// Mouse camera: turn the view, then let the game's own function go on from there.
void turn_for_sam(Runtime &rt, AllegrexContext &ctx) { vcs::mouse_turn_camera(rt.memory(), ctx.gpr[4], true); psprecomp::recomp_unit_0050(rt, ctx); }
void turn_for_other(Runtime &rt, AllegrexContext &ctx) { vcs::mouse_turn_camera(rt.memory(), ctx.gpr[4], false); kTurnForOtherCode(rt, ctx); }
// Wide windows: FPerspectiveMatrix(half angle, width, height, near, far) for the main view takes in more at the
// sides. What the game leaves out as invisible follows from this matrix. Its other cameras (placing HUD markers
// over things in the level) keep the PSP's shape, as the HUD does.
void perspective(Runtime &rt, AllegrexContext &ctx) {
    auto &m = rt.memory(); const float wide = vcs::gl_wide(); const std::uint32_t sp = ctx.gpr[29];
    // UpdateMatrices has a frame of 2880 bytes; FCameraSceneNode's constructor above it keeps its caller at +332.
    const std::uint32_t caller = wide > 1.0f && m.contains(sp + 3212u, 4u) ? m.load32(sp + 3212u) : 0u;
    if (caller != kMainViews[0] && caller != kMainViews[1]) { kPerspectiveCode(rt, ctx); return; }
    const auto arg = [&](int i) { return ctx.fpr[12 + i]; };
    const float t = std::tan(arg(0)), depth = arg(4) / (arg(4) - arg(3));
    const float out[16]{1.0f / (t * wide), 0, 0, 0, 0, arg(1) / t / arg(2), 0, 0, 0, 0, depth, 1, 0, 0, -arg(3) * depth, 0};
    for (std::uint32_t i = 0; i < 16u; ++i) m.store32(ctx.gpr[4] + i * 4u, std::bit_cast<std::uint32_t>(out[i]));
    ctx.set_gpr(2, ctx.gpr[4]); ctx.pc = ctx.gpr[31];
}
// Frame rate. The game waits until 1/30 s has passed since the frame began and then for the screen, which makes
// 30 frames a second in missions and 20 in the menu program. Above 30 that wait is left out and the buffer swap
// keeps the chosen pace. The engine moves things by the time a frame took, so the game's speed stays the same.
constexpr std::uint64_t kShortestFrame = 1250u;
// Two copies playing each other go through the same frames in step, so they keep the PSP's pace.
int frame_rate() { return vcs::sce_net_joined() ? 30 : vcs::settings().frame_rate; }
std::uint64_t frame_period() {
    const int rate = frame_rate(); if (rate == 30) return 0u;
    return rate <= 0 ? kShortestFrame : (1'000'000u + static_cast<unsigned>(rate) / 2u) / static_cast<unsigned>(rate);
}
bool is_frame_delay(const AllegrexContext &ctx) { return ctx.gpr[31] == kFrameDelay && frame_rate() != 30; }
// The game's clock adds each step to a float that soon has little precision left for short steps. This keeps the
// exact time. In missions appSeconds() is the time now; in the menu program it is the time of the frame, which
// the game moves on by 1/20 s per frame and the main loop waits for: here it moves on by what the frame took.
double clock_total = 0, frame_step = 0; std::uint64_t clock_from = 0, frame_from = 0; bool clock_runs = false;
bool own_pace() { return frame_rate() == 30; }
void exact_clock(Runtime &rt, AllegrexContext &ctx) {
    auto &m = rt.memory(); const std::uint64_t now = vcs::sce_guest_time_us(); const bool frame = ctx.gpr[31] == kLoopClock;
    if (own_pace()) { clock_runs = false; frame_step = 0; psprecomp::recomp_unit_0030(rt, ctx); return; }
    if (!clock_runs) { clock_total = std::bit_cast<float>(m.load32(kClockValue)); clock_from = frame_from = now; clock_runs = true; }
    if (frame) { frame_step = std::clamp(static_cast<double>(now - frame_from) * 1e-6, 0.0, 0.1); frame_from = now; }
#ifdef SCE_MENU
    if (frame) { clock_total += frame_step; m.store32(kWaited, std::bit_cast<std::uint32_t>(1.0f)); }
#else
    clock_total += static_cast<double>(now - clock_from) * 1e-6; clock_from = now;
#endif
    const float total = static_cast<float>(clock_total); m.store32(kClockValue, std::bit_cast<std::uint32_t>(total));
    ctx.fpr[0] = total; ctx.pc = ctx.gpr[31];
}
#ifdef SCE_MENU
void clock_step(Runtime &rt, AllegrexContext &ctx) { if (own_pace()) psprecomp::recomp_unit_0015(rt, ctx); else ctx.pc = ctx.gpr[31]; }
#endif
// UGameEngine::Tick(seconds): the main loop took them from two of those floats.
void exact_tick(Runtime &rt, AllegrexContext &ctx) {
    if (frame_step > 0 && std::abs(ctx.fpr[12] - frame_step) < 0.004) ctx.fpr[12] = static_cast<float>(frame_step);
#ifdef SCE_MENU
    // A match: both copies must take the very same steps, also for the first frame, which can come out shorter on one.
    if (vcs::match_running() && ctx.fpr[12] > 0) {
        static const bool diag = std::getenv("SCE_NET_POSITIONS") != nullptr;
        if (diag && std::abs(ctx.fpr[12] - 0.05f) > 0.001f) std::cerr << "[net-step] " << ctx.fpr[12] << "\n";
        ctx.fpr[12] = 0.05f;
    }
#endif
    psprecomp::recomp_unit_0106(rt, ctx);
}
#ifdef SCE_MENU
// SCE_NET_POSITIONS=1: where each copy has the player whose buttons it handles, for every frame of a match. The
// "own" lines of one copy and the "other" lines of the other must be the same.
void net_position(Runtime &rt, AllegrexContext &ctx, const char *who) {
    static const bool on = std::getenv("SCE_NET_POSITIONS") != nullptr; if (!on) return;
    auto &m = rt.memory(); const std::uint32_t node = ctx.gpr[4], pawn = m.load32(ctx.gpr[6] + 1488u);
    if (m.load32(node + 12u) == 5u && m.contains(pawn, 480u)) {
        std::ostringstream o; o << "[net-position] " << who << ' ' << m.load32(node + 28u); for (std::uint32_t i = 432u; i < 476u; i += 4u) o << ' ' << std::hex << m.load32(pawn + i);
        std::cerr << o.str() << "\n";
    }
}
// ENode::SendPadInfo and ReadPadInfo(node, buttons, player controller), once per frame each; 5 is a running match.
void net_send(Runtime &rt, AllegrexContext &ctx) {
    auto &m = rt.memory(); if (m.load32(ctx.gpr[4] + 12u) == 5u) vcs::match_own_turn(m, m.load32(ctx.gpr[4] + 28u), ctx.gpr[6]);
    net_position(rt, ctx, "own"); psprecomp::recomp_unit_0117(rt, ctx);
}
void net_read(Runtime &rt, AllegrexContext &ctx) {
    auto &m = rt.memory(); if (m.load32(ctx.gpr[4] + 12u) == 5u) vcs::match_other_turn(m.load32(ctx.gpr[4] + 28u), ctx.gpr[6]);
    net_position(rt, ctx, "other"); psprecomp::recomp_unit_0117(rt, ctx);
}
#endif
// PSPVolatileRecoveryManager rereads the level's display lists 1 KB per buffer swap after a dialog
// or load; on a PSP those swaps don't wait for the screen.
bool reloading(Runtime &rt) {
    const auto manager = rt.memory().load32(kRecovery);
    return manager != 0u && rt.memory().contains(manager, 1316u) && rt.memory().load32(manager + 1312u) == 1u;
}
// What BOOT.BIN shows before it starts a program. False: the player closed the window.
bool ending_shown = false;
bool play_movies(psprecomp::GuestMemory &ram, const std::filesystem::path &root) {
    constexpr std::uint32_t kCrossCircleStart = 0x6008u;
    const unsigned language = std::min(ram.load32(kSave - 8u), 4u);
    if (std::getenv("SCE_LOGOS")) {   // set by the first start. The disc doesn't let you skip these.
        unsetenv("SCE_LOGOS");
        return vcs::play_movie(root, "LOGO", 0u, kCrossCircleStart) && vcs::play_movie(root, "TOMCLANCY", 0u, kCrossCircleStart);
    }
    if (ram.load8(kRecord + 9u) != 0u) { ending_shown = true; if (!vcs::play_movie(root, "ENDGAME", language, 0u)) return false; }
    if (ram.load32(kMenuProgram) != 0u || ram.load32(kSave + 36u) != 0u || ram.load32(kLineLength) == 0u) return true;   // +36: continuing from a save
    std::string level = ram.read_c_string(kLine, 1024u); level = level.substr(0, level.find_first_of(". "));
    for (char &c : level) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (level == "10_1_1_jail") return vcs::play_movie(root, level + "_1", language, kCrossCircleStart) && vcs::play_movie(root, level + "_2", language, kCrossCircleStart);
    for (const char *m : {"01_1_1_columbia", "02_1_1_oilrig", "03_1_1_yugoslavia", "07_1_1_penthouse", "08_1_1_factory", "09_1_1_hq", "11_1_1_nsa"})
        if (level == m) return vcs::play_movie(root, level, language, kCrossCircleStart);
    return true;
}
std::filesystem::path record_file() { return std::filesystem::temp_directory_path() / ("splintercell-" + std::to_string(getpid()) + ".rec"); }
void write_record(psprecomp::GuestMemory &ram) {
    std::ofstream out(record_file(), std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(ram.raw_pointer(kRecord, kRecordSize)), kRecordSize);
    if (!out) throw psprecomp::Error("cannot write the hand-over record");
}
[[noreturn]] void start_program(bool menu, char **argv) {
    const auto exe = std::filesystem::read_symlink("/proc/self/exe").parent_path() / (menu ? "splintercell_m" : "splintercell");
    if (std::getenv("SCE_HANDOVER") || std::getenv("SCE_KEYS2")) {   // test runs: next program's keys and frames
        const char *keys = std::getenv("SCE_KEYS2"); setenv("SCE_KEYS", keys ? keys : "", 1); unsetenv("SCE_KEYS2");
        if (const char *d = std::getenv("PSPRECOMP_FRAME_DUMP_DIR")) setenv("PSPRECOMP_FRAME_DUMP_DIR", (std::string(d) + "/next").c_str(), 1);
    }
    setenv("SCE_HANDOVER", "1", 1);
    std::cerr << "[launcher] starting " << exe.filename().string() << "\n" << std::flush;
    execv(exe.c_str(), argv);
    throw psprecomp::Error("cannot start " + exe.string());
}
}
int main(int argc, char **argv) {
    try {
        const std::filesystem::path root = argc > 1 ? argv[1] : "game";
        vcs::initialize_vcs_configuration("host");
        const auto elf = psprecomp::Elf32Image::from_file(root / (std::string("PSP_GAME/USRDIR/SYSTEM/") + kProgram));
        psprecomp::Runtime runtime(32u * 1024u * 1024u);
        runtime.set_game_root(root);
        (void)elf.load_and_relocate(runtime.memory());
        std::uint32_t end = 0u;
        for (std::size_t i = 0; i < elf.segments().size(); ++i)
            if (elf.segments()[i].type == 1u) end = std::max(end, elf.segment_runtime_address(i) + elf.segments()[i].memory_size);
        psprecomp::register_generated_functions(runtime);
        const std::uint32_t args_at = (end + 0xFFu) & ~0xFFu;
        vcs::install_profile(runtime, args_at + 0x200u);
        vcs::sce_install(runtime);
        vcs::sce_swap_is_free = &reloading; vcs::sce_frame_period = &frame_period; vcs::sce_is_frame_delay = &is_frame_delay;
        std::string error;
        if (!vcs::initialize_ge_gpu_backend(error)) throw psprecomp::Error(error);
        const auto module = elf.find_module_info(runtime.memory());
        if (!module) throw psprecomp::Error("no module info");
        std::cerr << "[boot] image ends " << psprecomp::hex32(end) << ", gp " << psprecomp::hex32(module->gp)
                  << ", entry " << psprecomp::hex32(elf.runtime_entry()) << ", " << runtime.function_count() << " entries\n";
        runtime.cpu().set_gpr(28, module->gp);
        runtime.cpu().set_gpr(31, 0u);
        const std::string program = std::string("disc0:/PSP_GAME/USRDIR/SYSTEM/") + kProgram;
        auto &ram = runtime.memory();
        const auto text = [&](std::uint32_t at, const std::string &value) {
            for (std::uint32_t k = 0; k <= value.size(); ++k) ram.store8(at + k, static_cast<std::uint8_t>(value.c_str()[k]));
        };
        for (std::uint32_t k = 0; k < kRecordSize; k += 4u) ram.store32(kRecord + k, 0u);
        const char *handover = std::getenv("SCE_HANDOVER");   // set only by start_program
        if (handover) {
            std::ifstream in(record_file(), std::ios::binary);
            in.read(reinterpret_cast<char *>(ram.raw_pointer(kRecord, kRecordSize)), kRecordSize);
            if (!in) throw psprecomp::Error("cannot read the hand-over record");
            in.close(); std::error_code ec; std::filesystem::remove(record_file(), ec);
        } else {
            // First start: the blank record BOOT.BIN makes. SCE_MAP skips the menu; SCE_ARGS replaces the whole line.
            const char *map = std::getenv("SCE_MAP"), *extra = std::getenv("SCE_ARGS");
            const std::string level = map ? map : "";
            ram.store32(kRecord, 0x19771225u); ram.store32(kRecord + 4u, kRecordSize);
            ram.store8(kUfl, 1u);                                // use the packed -ufl level data
            ram.store32(kSave + 8u, 12u);                        // blank save slot
            for (const std::uint32_t k : {16u, 20u, 24u, 28u}) ram.store32(kSave + k, 100u);
            text(kSave + 86u, level.empty() || level[0] == 'S' ? "00_1_1_graveside" : level);
            ram.store32(kMenuProgram, level.empty() || level[0] == 'S' ? 1u : 0u);
            std::string line = level.empty() ? "" : level + ".unr ";
            if (extra) line = extra;
            text(kLine, line); ram.store32(kLineLength, static_cast<std::uint32_t>(line.size()));
        }
        const bool menu = ram.load32(kMenuProgram) != 0u || ram.load32(kLineLength) == 0u;
        if (!handover && menu) setenv("SCE_LOGOS", "1", 1);
        if (menu != kThisIsMenu) { write_record(ram); start_program(menu, argv); }
        std::string line = ram.load32(kLineLength) ? ram.read_c_string(kLine, 1024u) : "S_0_0_Menu.unr ";
        ram.store32(kMenuProgram, menu ? 1u : 0u);
        vcs::display_window_start();
        if (vcs::display_window_needs_restart()) {
            write_record(ram); setenv("SCE_HANDOVER", "1", 1); std::cerr << std::flush;
            execv("/proc/self/exe", argv); throw psprecomp::Error("cannot start again");
        }
        if (!play_movies(ram, root)) { std::cerr << "[stop] window closed during a video\n"; vcs::display_window_shutdown(); return 0; }
        if (line.find("-umd") == std::string::npos)
            line += std::string(" -lang en  -ufl ") + (menu ? "" : " -checkpoint ") + "-umd";
        text(kLine, line); ram.store32(kLineLength, static_cast<std::uint32_t>(line.size()));
        std::cerr << "[launcher] " << kProgram << " " << line << "\n";
        const std::string arguments = program + '\0' + " -uEdram " + '\0';
        for (std::uint32_t i = 0; i < arguments.size(); ++i)
            runtime.memory().store8(args_at + i, static_cast<std::uint8_t>(arguments[i]));
        runtime.cpu().set_gpr(4, static_cast<std::uint32_t>(arguments.size()));
        runtime.cpu().set_gpr(5, args_at);
        runtime.register_function(0x08804000u, &guest_print<4u, false>, "printf");
        runtime.register_function(kLogf, &guest_print<5u, true>, "FOutputDevice::Logf");
        runtime.register_function(kLogfType, &guest_print<6u, true>, "FOutputDevice::Logf(type)");
        runtime.register_function(kPerspective, &perspective, "wide view");
        runtime.register_function(kClock, &exact_clock, "clock"); runtime.register_function(kTick, &exact_tick, "engine tick");
#ifdef SCE_MENU
        runtime.register_function(kClockStep, &clock_step, "clock step");
        runtime.register_function(0x089D906Cu, &net_send, "ENode::SendPadInfo"); runtime.register_function(0x089D8B3Cu, &net_read, "ENode::ReadPadInfo");
#endif
        const bool main_menu = kThisIsMenu && (line.rfind("S_0_0", 0) == 0 || line.rfind("s_0_0", 0) == 0);   // the menu program also runs the bonus missions
        vcs::settings_enable(root / "PSP_GAME/USRDIR/SYSTEM/BIOST___.TTF", main_menu);
        if (!main_menu) { runtime.register_function(kTurnForSam, &turn_for_sam, "mouse camera"); runtime.register_function(kTurnForOther, &turn_for_other, "mouse camera"); }
        if (std::getenv("SCE_CHECK_ABI")) {
            psprecomp::set_runtime_pre_chained_call_hook(&abi_pre);
            psprecomp::set_runtime_post_chained_call_hook(&abi_post);
        }
        if (const char *w = std::getenv("SCE_CALLS")) {
            std::sscanf(w, "%lf-%lf", &call_from, &call_to); psprecomp::set_runtime_pre_chained_call_hook(&count_call);
        }
        if (const char *w = std::getenv("SCE_WALL")) { std::sscanf(w, "%f,%f", &wall_x0, &wall_x1); psprecomp::set_runtime_pre_chained_call_hook(&show_wall); }
        if (std::getenv("SCE_PAWN")) psprecomp::set_runtime_pre_chained_call_hook(&show_pawn);
        if (std::getenv("SCE_COUNT")) psprecomp::set_runtime_pre_chained_call_hook(&count_walls);
        if (std::getenv("SCE_ZONE")) psprecomp::set_runtime_pre_chained_call_hook(&show_zone);
        vcs::display_window_start(); vcs::install_display_heartbeat(); vcs::install_starvation_preemption();
        if (std::getenv("SCE_WATCH")) std::thread(watch, &runtime).detach();
        const char *limit = std::getenv("PSPRECOMP_MAX_DISPATCHES");
        runtime.run(elf.runtime_entry(), limit ? std::strtoull(limit, nullptr, 0) : ~0ull);
        std::cerr << "[stop] " << runtime.stop_reason() << "\n";
        runtime.report_hle_histogram();
        vcs::audio_output_shutdown(); vcs::display_window_shutdown(); vcs::shutdown_ge_gpu_backend();
        if (runtime.stop_reason() == "game unloaded itself" && ram.load32(kRecord) == 0x19771225u) {
            std::cerr << "[launcher] next: menu=" << ram.load32(kMenuProgram) << " line=" << ram.read_c_string(kLine, 1024u) << "\n";
            // Quit Game in a mission asks for the menu again; on a PC, quitting closes the game. After the
            // last mission (+9) the menu does follow.
            if (!kThisIsMenu && (ram.load32(kMenuProgram) != 0u || ram.load32(kLineLength) == 0u) && ram.load8(kRecord + 9u) == 0u) {
                std::cerr << "[launcher] quit\n"; return 0;
            }
            if (kThisIsMenu && ending_shown) ram.store8(kRecord + 9u, 0u);   // don't show the ending again
            write_record(ram);
            start_program(ram.load32(kMenuProgram) != 0u || ram.load32(kLineLength) == 0u, argv);
        }
        return 0;
    } catch (const std::exception &e) { std::cerr << "[error] " << e.what() << "\n"; return 1; }
}
