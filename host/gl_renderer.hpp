// OpenGL 4.5 renderer for the PSP's graphics commands. ge_renderer.cpp does the PSP side (vertex formats,
// lighting, clipping) and hands over screen-space triangles plus the drawing state; see gl_submit.inc.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
struct SDL_Window;
namespace vcs {
struct GlVertex {
    float x, y, z, inv_w;            // PSP screen coordinates, depth 0..65535
    float u, v, q, fog;              // texture position in texels
    std::uint32_t rgba;
    float clamp[4]{-1e9f, -1e9f, 1e9f, 1e9f};  // sprites: stay inside their own part of the texture
};
struct GlState {
    std::uint32_t fb{}, fb_stride{}, fb_format{}, depth{}, depth_stride{}, write_mask{};
    int x0{}, y0{}, x1{}, y1{};      // scissor, inclusive
    bool clear{}, clear_color{}, clear_alpha{}, clear_depth{};
    bool depth_test{}, depth_write{}; std::uint32_t depth_func{};
    bool blend{}; std::uint32_t equation{}, source{}, dest{}, fix_source{}, fix_dest{};
    bool alpha_test{}; std::uint32_t alpha_func{}, alpha_ref{}, alpha_mask{};
    bool fog{}; std::uint32_t fog_color{};
    bool texture{}, texture_alpha{}, texture_double{}; std::uint32_t texture_func{}, texture_env{};
    bool linear{}, clamp_u{}, clamp_v{}, from_surface{};
    std::uint32_t tex_address{}, tex_width{}, tex_height{}, tex_format{}, clut_shift{}, clut_mask{}, clut_start{}, clut_wrap{};
    unsigned tex_id{}, clut_id{};
    int kind{};                     // 0: the 3D scene, 1: placed in PSP pixels (clears, effects), 2: HUD and menus, 3: 3D inside those
};
// Window side (sdl_window.cpp)
bool gl_wanted() noexcept;                      // SCE_RENDERER=gl
bool gl_start(SDL_Window *window);              // false: use the CPU renderer
void gl_stop() noexcept;
void gl_set_size(int scale, int aspect);        // scale 0: match the window; aspect as in Settings. SCE_GL_SCALE wins
float gl_wide() noexcept;                       // how much wider than the PSP's 480:272 the picture is, 1 or more
bool gl_present_surface(std::uint32_t address); // false: nothing drawn there
extern std::uint64_t frames_shown;              // new pictures so far, for the frame rate counter
void gl_present_rgba(std::span<const std::byte> rgba, std::uint32_t w, std::uint32_t h);
// Drawing side (gl_submit.inc)
bool gl_active() noexcept;
bool gl_compare() noexcept;                     // SCE_GL_COMPARE=N: draw with both and compare every N vblanks
bool gl_has_surface(std::uint32_t address) noexcept;
unsigned gl_find_texture(std::uint64_t key, bool &check);          // 0: unknown; check: contents not verified since the last list
bool gl_same_contents(std::uint64_t key, std::uint64_t contents);
unsigned gl_store_texture(std::uint64_t key, std::uint64_t contents, std::uint32_t w, std::uint32_t h, const void *rgba);
void gl_draw(const GlState &state, const GlVertex *vertices, std::size_t count);
// Reads a drawn screen back at PSP size (RGBA). False when nothing was drawn there.
bool gl_read_native(std::uint32_t address, std::vector<std::uint8_t> &rgba);
struct FramebufferDescription;
}
namespace psprecomp { class GuestMemory; }
namespace vcs {
// Around each command list: picks up pictures the game wrote into video memory itself (the loading screens).
struct GlListScope { explicit GlListScope(const psprecomp::GuestMemory &memory); ~GlListScope(); };
void gl_vblank(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint64_t vblank); // comparison and test pictures
}
