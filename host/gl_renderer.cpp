// OpenGL 4.5 renderer; see gl_renderer.hpp. One shader covers every PSP drawing state.
//
// Each PSP picture in video memory ("surface") becomes a texture SCALE times its size. Row 0 is the top row, so
// PSP coordinates are used unchanged. In a wide window the pictures get more pixels across: PSP column 0..480 is
// then the whole width. The game's own view is widened to fit (main.cpp); HUD and menus keep their shape in the
// middle, see hud(). Colours are kept at 8 bits; depth keeps the PSP's 16-bit steps, so
// surfaces that touch resolve the same way as on the PSP.
#include "gl_renderer.hpp"
#include "settings.hpp"
#include "base/framebuffer_capture.hpp"
#include "psprecomp/guest_memory.hpp"
#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>
#include <SDL.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
namespace vcs {
namespace {
#define GL_LIST(X) X(GetString) X(GetIntegerv) X(CreateTextures) X(DeleteTextures) X(TextureStorage2D) X(TextureSubImage2D) X(TextureParameteri) \
    X(CreateFramebuffers) X(DeleteFramebuffers) X(NamedFramebufferTexture) X(CheckNamedFramebufferStatus) X(BindFramebuffer) X(BlitNamedFramebuffer) \
    X(ClearNamedFramebufferfv) X(NamedFramebufferReadBuffer) X(ReadPixels) X(CreateBuffers) X(DeleteBuffers) X(NamedBufferStorage) \
    X(MapNamedBufferRange) X(BindBufferRange) X(CreateVertexArrays) X(BindVertexArray) X(VertexArrayVertexBuffer) X(EnableVertexArrayAttrib) \
    X(VertexArrayAttribFormat) X(VertexArrayAttribBinding) X(CreateShader) X(ShaderSource) X(CompileShader) X(GetShaderiv) X(GetShaderInfoLog) \
    X(CreateProgram) X(AttachShader) X(LinkProgram) X(GetProgramiv) X(GetProgramInfoLog) X(UseProgram) X(CreateSamplers) X(SamplerParameteri) \
    X(BindSampler) X(BindTextureUnit) X(CopyImageSubData) X(Enable) X(Disable) X(DepthFunc) X(DepthMask) X(ColorMask) X(BlendEquation) \
    X(BlendFuncSeparate) X(Viewport) X(Scissor) X(DrawArrays) X(FenceSync) X(ClientWaitSync) X(DeleteSync) X(PixelStorei) X(GetError) X(Flush)
struct Functions {
#define X(n) decltype(::gl##n) *n;
    GL_LIST(X)
#undef X
} gl;
struct Surface { unsigned color{}, fbo{}; std::uint32_t stride{}, rows{272}, format{}, bpp{2}; bool screen{}; std::uint64_t depth{~0ull}; std::vector<std::uint8_t> seen; };   // seen: the PSP's memory at the last look
struct Texture { unsigned id{}; std::uint64_t contents{}; std::uint32_t list{}, frame{}, bytes{}; };
struct Block {                       // std140, one per draw
    float fix_source[4], fix_dest[4], env[4], fog[4];
    std::int32_t tex[4], alpha[4], blend[4], clut[4], mode[4], wrap[4], size[4], origin[4];
    float target[4];
};
constexpr std::size_t kRing = 24u << 20u; constexpr int kFrames = 3;
SDL_Window *window; SDL_GLContext context; bool active, software;   // software: no graphics card, the processor draws (virtual machines)
 int scale = 1, across = 8, fixed_scale, fixed_aspect, compare; float wide = 1;   // pixels per PSP pixel: scale down, across/8 sideways
std::map<std::uint32_t, Surface> surfaces; std::map<std::uint64_t, Surface> parked;   // parked: same place, another width
std::map<std::uint64_t, unsigned> depths;                                          // by address and width
std::unordered_map<std::uint64_t, Texture> textures;
std::uint32_t list_number = 1, frame_number = 1; std::size_t texture_bytes;
unsigned program, vao, samplers[8], snapshot, snapshot_w, upload, upload_w, upload_h, upload_fbo, small_tex, small_fbo;
unsigned ring[kFrames]; std::byte *ring_at[kFrames]; GLsync ring_fence[kFrames]; int ring_now; std::size_t ring_used;
std::set<std::string> told; const psprecomp::GuestMemory *guest;
int px(int x) { return x * across / 8; }                                              // PSP column -> pixel
float hud(float x) { return 240.0f + (x - 240.0f) / wide; }                           // column of the HUD's 480:272 -> column of the whole picture
void tell(const std::string &what) { if (told.insert(what).second) std::cerr << "[gl] " << what << "\n"; }

const char *kVertex = R"(#version 450 core
layout(location=0) in vec4 p; layout(location=1) in vec4 t; layout(location=2) in vec4 c; layout(location=3) in vec4 lim;
layout(std140, binding=0) uniform S { vec4 fixS, fixD, env, fogc; ivec4 tex, alpha, blend, clut, mode, wrap, size, origin; vec4 target; };
out vec3 uvq; out vec4 col; out float fog; noperspective out float z; flat out vec4 bounds;
void main() {
    float w = 1.0 / p.w;
    gl_Position = vec4(((p.xy + target.xy) / target.zw * 2.0 - 1.0) * w, 0.0, w);
    uvq = t.xyz; fog = t.w; col = c; z = p.z; bounds = lim;
})";
const char *kFragment = R"(#version 450 core
layout(std140, binding=0) uniform S { vec4 fixS, fixD, env, fogc; ivec4 tex, alpha, blend, clut, mode, wrap, size, origin; vec4 target; };
layout(binding=0) uniform sampler2D image; layout(binding=1) uniform sampler2D surf; layout(binding=2) uniform sampler2D palette;
in vec3 uvq; in vec4 col; in float fog; noperspective in float z; flat in vec4 bounds;
layout(location=0, index=0) out vec4 o0; layout(location=0, index=1) out vec4 o1;
vec4 bytes(vec4 v) { return floor(v * 255.0 + 0.5); }
vec4 mul(vec4 a, vec4 b) { return floor((a * b + 127.0) / 255.0); }
uint e5(uint v) { v &= 31u; return (v << 3) | (v >> 2); }
uint e6(uint v) { v &= 63u; return (v << 2) | (v >> 4); }
uint e4(uint v) { v &= 15u; return v * 17u; }
uint raw(uvec4 c, int f) {
    if (f == 0) return (c.r >> 3) | ((c.g >> 2) << 5) | ((c.b >> 3) << 11);
    if (f == 1) return (c.r >> 3) | ((c.g >> 3) << 5) | ((c.b >> 3) << 10) | ((c.a >> 7) << 15);
    if (f == 2) return (c.r >> 4) | ((c.g >> 4) << 4) | ((c.b >> 4) << 8) | ((c.a >> 4) << 12);
    return c.r | (c.g << 8) | (c.b << 16) | (c.a << 24);
}
// One texel of a surface, read the way the texture format says. mode: clear, fog, surface format, texture format
vec4 texel(ivec2 at) {
    ivec2 n = ivec2(size.x * size.w / 8, size.y * size.z);
    at.x = wrap.x != 0 ? clamp(at.x, 0, n.x - 1) : int(mod(float(at.x), float(n.x)));
    at.y = wrap.y != 0 ? clamp(at.y, 0, n.y - 1) : int(mod(float(at.y), float(n.y)));
    vec4 c = bytes(texelFetch(surf, at + ivec2(origin.x * size.w / 8, origin.y * size.z), 0));
    if (mode.w == mode.z) {
        if (mode.z == 0) c.a = 255.0; else if (mode.z == 1) c.a = c.a >= 128.0 ? 255.0 : 0.0;
        return c;
    }
    uint r = raw(uvec4(c), mode.z);
    if (mode.w >= 4) return bytes(texelFetch(palette, ivec2(int((((r >> clut.x) & uint(clut.y)) | uint(clut.z)) & uint(clut.w)), 0), 0));
    if (mode.w == 0) return vec4(e5(r), e6(r >> 5), e5(r >> 11), 255u);
    if (mode.w == 1) return vec4(e5(r), e5(r >> 5), e5(r >> 10), (r & 0x8000u) != 0u ? 255u : 0u);
    if (mode.w == 2) return vec4(e4(r), e4(r >> 4), e4(r >> 8), e4(r >> 12));
    return c;
}
vec4 surface(vec2 uv) {
    vec2 p = uv * vec2(float(size.w) / 8.0, float(size.z));
    if (wrap.z == 0) return texel(ivec2(floor(p)));
    p -= 0.5; ivec2 b = ivec2(floor(p)); vec2 f = fract(p);
    return floor(mix(mix(texel(b), texel(b + ivec2(1, 0)), f.x), mix(texel(b + ivec2(0, 1)), texel(b + ivec2(1, 1)), f.x), f.y) + 0.5);
}
bool passes(int f, uint a, uint b) {
    switch (f) { case 0: return false; case 1: return true; case 2: return a == b; case 3: return a != b;
                 case 4: return a < b; case 5: return a <= b; case 6: return a > b; }
    return a >= b;
}
vec4 factor(int f, vec4 s, vec4 fix) {
    switch (f) {
    case 0: return s; case 1: return 1.0 - s; case 2: return vec4(s.a); case 3: return vec4(1.0 - s.a);
    case 6: return vec4(min(1.0, 2.0 * s.a)); case 7: return vec4(min(1.0, 2.0 * (1.0 - s.a))); case 10: return fix; }
    return vec4(1.0);
}
void main() {
    vec4 c = bytes(col);
    if (tex.x != 0) {
        if (abs(uvq.z) < 1e-20) discard;
        vec2 uv = clamp(uvq.xy / uvq.z, bounds.xy, bounds.zw);
        vec4 t = tex.x == 1 ? bytes(textureLod(image, uv / vec2(size.xy), 0.0)) : surface(uv);
        float a = tex.z != 0 ? mul(c, t).a : c.a;
        if (tex.y == 0) c = vec4(mul(c, t).rgb, a);
        else if (tex.y == 1) { float k = tex.z != 0 ? t.a : 255.0; c.rgb = floor((t.rgb * k + c.rgb * (255.0 - k) + 127.0) / 255.0); }
        else if (tex.y == 2) c = vec4(floor((c.rgb * (255.0 - t.rgb) + env.rgb * 255.0 * t.rgb + 127.0) / 255.0), a);
        else if (tex.y == 3) c = vec4(t.rgb, tex.z != 0 ? t.a : c.a);
        else if (tex.y == 4) c = vec4(min(c.rgb + t.rgb, 255.0), a);
        else c = t;
        if (tex.w != 0) c.rgb = min(c.rgb * 2.0, 255.0);
    }
    if (alpha.x != 0 && !passes(alpha.y, uint(c.a) & uint(alpha.w), uint(alpha.z) & uint(alpha.w))) discard;
    if (mode.y != 0) { float k = floor(clamp(fog, 0.0, 1.0) * 255.0 + 0.5); c.rgb = floor((c.rgb * k + fogc.rgb * 255.0 * (255.0 - k) + 127.0) / 255.0); }
    gl_FragDepth = floor(clamp(z, 0.0, 65535.0)) / 65536.0;
    // The PSP keeps 5 or 6 bits a colour and rounds every write down. Take off the average loss instead of the
    // bits themselves: the same dark tones, without the bands.
    vec3 loss = origin.z == 3 ? vec3(0.0) : origin.z == 2 ? vec3(7.5) : origin.z == 1 ? vec3(3.5) : vec3(3.5, 1.5, 3.5);
    if (blend.x == 0) c.rgb = clamp((c.rgb - loss) * 255.0 / (255.0 - 2.0 * loss), 0.0, 255.0);
    c /= 255.0; o0 = c; o1 = vec4(1.0);
    if (blend.x != 0) {
        if (blend.y >= 2 && blend.y != 4 && blend.y != 5) o0 = c * factor(blend.y, c, fixS);
        o1 = factor(blend.z, c, fixD);
        if (blend.w == 0) o0.rgb = max(o0.rgb - loss / 255.0 * (1.0 - o0.rgb), 0.0);
    }
})";
unsigned shader(GLenum kind, const char *text) {
    const unsigned s = gl.CreateShader(kind); gl.ShaderSource(s, 1, &text, nullptr); gl.CompileShader(s);
    int ok = 0; gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]{}; gl.GetShaderInfoLog(s, sizeof log, nullptr, log); std::cerr << "[gl] shader: " << log << "\n"; return 0; }
    return s;
}
unsigned make_texture(GLenum format, int w, int h) {
    unsigned t = 0; gl.CreateTextures(GL_TEXTURE_2D, 1, &t); gl.TextureStorage2D(t, 1, format, w, h);
    gl.TextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST); gl.TextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return t;
}
void make_surface_image(Surface &s) {
    s.color = make_texture(GL_RGBA8, px(static_cast<int>(s.stride)), static_cast<int>(s.rows) * scale);
    gl.CreateFramebuffers(1, &s.fbo); gl.NamedFramebufferTexture(s.fbo, GL_COLOR_ATTACHMENT0, s.color, 0); s.depth = ~0ull;
    const float black[4]{0, 0, 0, 1}; gl.Disable(GL_SCISSOR_TEST); gl.ColorMask(1, 1, 1, 1);
    gl.ClearNamedFramebufferfv(s.fbo, GL_COLOR, 0, black);
}
// PSP address -> surface and position inside it. Pictures side by side in one row share a surface.
Surface *find_surface(std::uint32_t address, int &x, int &y) {
    address &= 0x1FFFFFu;
    auto it = surfaces.upper_bound(address);
    if (it == surfaces.begin()) return nullptr;
    --it; Surface &s = it->second; const std::uint32_t row = s.stride * s.bpp, offset = address - it->first;
    if (offset >= row * s.rows) return nullptr;
    y = static_cast<int>(offset / row); x = static_cast<int>(offset % row / s.bpp);
    return &s;
}
// Copies what the game wrote into the PSP's own memory since the last look. Only the box around the changes is
// taken, or the whole picture when that box covers most of the screen.
void take_guest_writes(std::uint32_t base, Surface &s) {
    const std::size_t row = s.stride * s.bpp, bytes = row * s.rows;
    const std::uint8_t *now = guest ? guest->raw_pointer(0x04000000u + base, bytes) : nullptr;
    if (!now) return;
    if (s.seen.empty()) s.seen.assign(bytes, 0u);
    std::size_t x0 = row, x1 = 0, y0 = s.rows, y1 = 0;
    for (std::size_t y = 0; y < s.rows; ++y) {
        const std::uint8_t *p = now + y * row, *q = s.seen.data() + y * row;
        if (std::memcmp(p, q, row) == 0) continue;
        std::size_t a = 0, b = row; while (p[a] == q[a]) ++a; while (p[b - 1] == q[b - 1]) --b;
        x0 = std::min(x0, a); x1 = std::max(x1, b); y0 = std::min(y0, y); y1 = y + 1;
    }
    if (y1 == 0) return;
    std::memcpy(s.seen.data(), now, bytes);
    int left = static_cast<int>(x0 / s.bpp), right = static_cast<int>((x1 + s.bpp - 1) / s.bpp), top = static_cast<int>(y0), bottom = static_cast<int>(y1);
    if ((right - left) * (bottom - top) > 480 * 272 / 2) { left = top = 0; right = static_cast<int>(s.stride); bottom = static_cast<int>(s.rows); }
    const auto rgba = decode_framebuffer_rgba(*guest, FramebufferDescription{0x04000000u + base, s.stride, s.rows, s.stride, s.format});
    const int w = static_cast<int>(s.stride), h = static_cast<int>(s.rows);
    unsigned t = make_texture(GL_RGBA8, w, h), f = 0; gl.CreateFramebuffers(1, &f); gl.NamedFramebufferTexture(f, GL_COLOR_ATTACHMENT0, t, 0);
    gl.TextureSubImage2D(t, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    gl.Disable(GL_SCISSOR_TEST); gl.ColorMask(1, 1, 1, 1);
    const auto column = [&](int x) { return s.screen && across != 8 * scale ? static_cast<int>(std::lround(hud(static_cast<float>(x)) * static_cast<float>(across) / 8.0f)) : px(x); };
    if (s.screen && wide > 1.0f) {     // loading pictures keep their shape
        right = std::min(right, 480); left = std::min(left, right);
        if (right - left == 480 && bottom - top > 200) { const float black[4]{0, 0, 0, 1}; gl.ClearNamedFramebufferfv(s.fbo, GL_COLOR, 0, black); }
    }
    gl.BlitNamedFramebuffer(f, s.fbo, left, top, right, bottom, column(left), top * scale, column(right), bottom * scale, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl.DeleteFramebuffers(1, &f); gl.DeleteTextures(1, &t);
}
void remember_guest() {
    for (auto &[base, s] : surfaces)
        if (const std::uint8_t *now = guest->raw_pointer(0x04000000u + base, s.stride * s.bpp * s.rows)) s.seen.assign(now, now + s.stride * s.bpp * s.rows);
}
Surface &target_surface(const GlState &g, int &x, int &y) {
    const std::uint32_t bpp = g.fb_format == 3u ? 4u : 2u;
    if (Surface *s = find_surface(g.fb, x, y)) {
        if (s->stride == g.fb_stride && s->bpp == bpp) { s->format = g.fb_format; return *s; }
        for (auto it = surfaces.begin(); it != surfaces.end(); ++it)
            if (&it->second == s) { parked[(std::uint64_t{it->first} << 32u) | (s->stride << 3u) | s->bpp] = std::move(*s); surfaces.erase(it); break; }
    }
    const std::uint32_t row = g.fb_stride * bpp, base = g.fb - g.fb % row;
    Surface &s = surfaces[base];
    if (const auto it = parked.find((std::uint64_t{base} << 32u) | (g.fb_stride << 3u) | bpp); it != parked.end()) {
        s = std::move(it->second); parked.erase(it); s.format = g.fb_format; s.seen.clear();
        if (guest) if (const std::uint8_t *now = guest->raw_pointer(0x04000000u + base, row * s.rows)) s.seen.assign(now, now + row * s.rows);
        return s;
    }
    s = Surface{}; s.stride = g.fb_stride; s.format = g.fb_format; s.bpp = bpp; s.screen = s.stride == 512u && (base == 0u || base == 0x44000u); make_surface_image(s); take_guest_writes(base, s);
    y = 0; x = static_cast<int>(g.fb % row / bpp);
    std::cerr << "[gl] picture at " << base << ", " << s.stride << " wide, format " << s.format << "\n";
    return s;
}
void attach_depth(Surface &s, std::uint32_t address, std::uint32_t width) {
    const std::uint64_t key = (std::uint64_t{address} << 32u) | width;
    if (s.depth == key) return;
    unsigned &d = depths[key];
    if (d == 0u) {
        d = make_texture(GL_DEPTH_COMPONENT32F, px(static_cast<int>(width)), 272 * scale);
        gl.NamedFramebufferTexture(s.fbo, GL_DEPTH_ATTACHMENT, d, 0);
        const float zero = 0; gl.Disable(GL_SCISSOR_TEST); gl.DepthMask(1); gl.ClearNamedFramebufferfv(s.fbo, GL_DEPTH, 0, &zero);
    } else gl.NamedFramebufferTexture(s.fbo, GL_DEPTH_ATTACHMENT, d, 0);
    s.depth = key;
}
void next_ring() {
    ring_fence[ring_now] = gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    ring_now = (ring_now + 1) % kFrames; ring_used = 0;
    if (ring_fence[ring_now]) {
        while (gl.ClientWaitSync(ring_fence[ring_now], GL_SYNC_FLUSH_COMMANDS_BIT, 1'000'000'000ull) == GL_TIMEOUT_EXPIRED) {}
        gl.DeleteSync(ring_fence[ring_now]); ring_fence[ring_now] = nullptr;
    }
}
// The picture's shape for a window: 480:272 unless the window (or the chosen aspect ratio) is wider.
float shape(int ww, int wh) {
    if (compare > 0 || ww <= 0 || wh <= 0) return 1.0f;
    constexpr float shapes[4]{0.0f, 480.0f / 272.0f, 43.0f / 18.0f, 32.0f / 9.0f};   // 43:18 is 3440 x 1440
    const float w = (fixed_aspect ? shapes[fixed_aspect] : static_cast<float>(ww) / static_cast<float>(wh)) * 272.0f / 480.0f;
    return w < 1.02f ? 1.0f : std::min(w, 2.2f);
}
void set_size(int wanted, float wanted_wide) {
    wanted = std::clamp(wanted, 1, 8);
    // Whole eighths, so that everything 8 PSP pixels wide stays on whole pixels.
    const int sideways = wanted_wide > 1.0f ? static_cast<int>(std::lround(static_cast<float>(wanted) * wanted_wide * 8.0f)) : wanted * 8;
    wide = wanted_wide;
    if (wanted == scale && sideways == across) return;
    const int old = scale, old_across = across; scale = wanted; across = sideways;
    for (auto &d : depths) gl.DeleteTextures(1, &d.second);
    for (auto &p : parked) { gl.DeleteFramebuffers(1, &p.second.fbo); gl.DeleteTextures(1, &p.second.color); }
    parked.clear();
    depths.clear(); gl.Disable(GL_SCISSOR_TEST); gl.ColorMask(1, 1, 1, 1);
    for (auto &[base, s] : surfaces) {
        const Surface was = s; make_surface_image(s);
        const int w = static_cast<int>(s.stride), h = static_cast<int>(s.rows);
        gl.NamedFramebufferTexture(was.fbo, GL_DEPTH_ATTACHMENT, 0, 0);
        gl.BlitNamedFramebuffer(was.fbo, s.fbo, 0, 0, w * old_across / 8, h * old, 0, 0, px(w), h * scale, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        gl.DeleteFramebuffers(1, &was.fbo); gl.DeleteTextures(1, &was.color);
    }
    if (snapshot) { gl.DeleteTextures(1, &snapshot); snapshot = 0u; }
    std::cerr << "[gl] drawing at " << px(480) << "x" << 272 * scale << "\n";
}
// Shows part of a framebuffer (top row first) as large as fits in the window, then flips. ratio: width / height to show it in
void show(unsigned fbo, int x, int y, int w, int h, float ratio) {
    int ww = 0, wh = 0; SDL_GL_GetDrawableSize(window, &ww, &wh);
    if (ww > 0 && wh > 0) {
        int dw = ww, dh = static_cast<int>(static_cast<float>(ww) / ratio + 0.01f); if (dh > wh) { dh = wh; dw = static_cast<int>(static_cast<float>(wh) * ratio + 0.01f); }
        if (ww - dw <= 2) dw = ww;
        if (wh - dh <= 2) dh = wh;
        const int dx = (ww - dw) / 2, dy = (wh - dh) / 2; const float black[4]{0, 0, 0, 1};
        gl.Disable(GL_SCISSOR_TEST); gl.ColorMask(1, 1, 1, 1); gl.ClearNamedFramebufferfv(0, GL_COLOR, 0, black);
        gl.BlitNamedFramebuffer(fbo, 0, x, y, x + w, y + h, dx, dy + dh, dx + dw, dy, GL_COLOR_BUFFER_BIT, dw == w && dh == h ? GL_NEAREST : GL_LINEAR);
    }
    if (wh > 0) {
        gl.Enable(GL_SCISSOR_TEST); gl.ColorMask(1, 1, 1, 1);
        draw_fps_counter(wh, frames_shown, [&](int fx, int fy, int fw, int fh, std::uint32_t rgb) {
            const float c[4]{static_cast<float>(rgb >> 16 & 255u) / 255, static_cast<float>(rgb >> 8 & 255u) / 255, static_cast<float>(rgb & 255u) / 255, 1};
            gl.Scissor(fx, wh - fy - fh, fw, fh); gl.ClearNamedFramebufferfv(0, GL_COLOR, 0, c); });
        gl.Disable(GL_SCISSOR_TEST);
    }
    // SCE_GL_WINDOW=N: every Nth picture exactly as it lands in the window, into SCE_GL_SHOTS
    static const int each = [] { const char *t = std::getenv("SCE_GL_WINDOW"); return t && std::getenv("SCE_GL_SHOTS") ? std::atoi(t) : 0; }();
    if (each > 0 && frame_number % static_cast<unsigned>(each) == 0u) {
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(ww) * wh * 3u); gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0); gl.ReadPixels(0, 0, ww, wh, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        char name[64]; std::snprintf(name, sizeof name, "/window_%06u.ppm", frame_number); std::ofstream o(std::string(std::getenv("SCE_GL_SHOTS")) + name, std::ios::binary);
        o << "P6\n" << ww << " " << wh << "\n255\n"; for (int y = wh; y-- > 0;) o.write(reinterpret_cast<const char *>(&rgb[static_cast<std::size_t>(y) * ww * 3u]), ww * 3);
    }
    SDL_GL_SwapWindow(window);
    if (wh > 0) set_size(fixed_scale ? fixed_scale : software ? 1 : (wh + 271) / 272, shape(ww, wh));
    next_ring(); ++frame_number;
    if (texture_bytes > (1u << 30u) || frame_number % 600u == 0u)     // drop pictures unused for 10 seconds
        for (auto it = textures.begin(); it != textures.end();)
            if (frame_number - it->second.frame > 600u) { texture_bytes -= it->second.bytes; gl.DeleteTextures(1, &it->second.id); it = textures.erase(it); } else ++it;
}
void rgba_floats(std::uint32_t c, float *out) { for (int i = 0; i < 4; ++i) out[i] = static_cast<float>((c >> (i * 8)) & 255u) / 255.0f; }
// SCE_GL_STEP=VBLANK (with SCE_GL_COMPARE): from then on for two vblanks, compares after every draw and names the draws that part ways.
int step_state; std::string step_text; std::uint32_t step_base; int step_draw; std::map<std::uint32_t, double> step_off;
void step_check() {
    static const bool all = std::getenv("SCE_GL_STEP_ALL") != nullptr;    // just list every draw
    if (all) { if (!step_text.empty()) std::cerr << "[gl-step] " << step_text << "\n"; step_text.clear(); return; }
    if (step_state != 1 || step_text.empty() || !guest) return;
    const auto it = surfaces.find(step_base); if (it == surfaces.end()) return;
    const Surface &s = it->second; const int w = static_cast<int>(s.stride), h = static_cast<int>(s.rows);
    const auto cpu = decode_framebuffer_rgba(*guest, FramebufferDescription{0x04000000u + step_base, s.stride, s.rows, s.stride, s.format});
    static std::vector<std::uint8_t> mine; mine.resize(cpu.size());
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, s.fbo); gl.ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, mine.data());
    int off = 0, at = -1;
    for (int i = 0; i < w * h; ++i) { int d = 0; for (int c = 0; c < (s.format == 1u ? 4 : 3); ++c) d = std::max(d, std::abs(static_cast<int>(cpu[i * 4 + c]) - (c == 3 ? (mine[i * 4 + 3] >= 128 ? 255 : 0) : mine[i * 4 + c]))); if (d > 24) { ++off; at = i; } }
    const double now = 100.0 * off / (w * h); double &was = step_off[step_base];
    if (std::fabs(now - was) > 0.3) { std::cerr << "[gl-step] " << step_text << " off " << was << "% -> " << now << "%";
        if (at >= 0) { std::cerr << " e.g. " << at % w << "," << at / w << " cpu"; for (int c = 0; c < 4; ++c) std::cerr << " " << static_cast<int>(cpu[at * 4 + c]); std::cerr << " gl"; for (int c = 0; c < 4; ++c) std::cerr << " " << static_cast<int>(mine[at * 4 + c]); }
        std::cerr << "\n"; }
    was = now; step_text.clear();
}
}
bool gl_wanted() noexcept { const char *t = std::getenv("SCE_RENDERER"); return t && std::string(t) == "gl"; }
bool gl_active() noexcept { return active; }
bool gl_compare() noexcept { return compare > 0; }
bool gl_start(SDL_Window *w) {
    window = w; context = SDL_GL_CreateContext(w);
    if (!context) { std::cerr << "[gl] " << SDL_GetError() << "; using the CPU renderer\n"; return false; }
    bool missing = false;
#define X(n) gl.n = reinterpret_cast<decltype(gl.n)>(SDL_GL_GetProcAddress("gl" #n)); if (!gl.n) { missing = true; std::cerr << "[gl] no gl" #n "\n"; }
    GL_LIST(X)
#undef X
    const unsigned v = missing ? 0u : shader(GL_VERTEX_SHADER, kVertex), f = missing ? 0u : shader(GL_FRAGMENT_SHADER, kFragment);
    int ok = 0;
    if (v && f) { program = gl.CreateProgram(); gl.AttachShader(program, v); gl.AttachShader(program, f); gl.LinkProgram(program); gl.GetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) { char log[2048]{}; gl.GetProgramInfoLog(program, sizeof log, nullptr, log); std::cerr << "[gl] " << log << "\n"; } }
    if (!ok) { SDL_GL_DeleteContext(context); context = nullptr; return false; }
    SDL_GL_SetSwapInterval(0);
    gl.CreateVertexArrays(1, &vao);
    for (const auto &[i, n, type, norm, at] : {std::tuple{0, 4, GL_FLOAT, 0, 0}, {1, 4, GL_FLOAT, 0, 16}, {2, 4, GL_UNSIGNED_BYTE, 1, 32}, {3, 4, GL_FLOAT, 0, 36}}) {
        gl.EnableVertexArrayAttrib(vao, i); gl.VertexArrayAttribFormat(vao, i, n, type, norm, at); gl.VertexArrayAttribBinding(vao, i, 0);
    }
    gl.CreateBuffers(kFrames, ring); constexpr GLbitfield bits = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    for (int i = 0; i < kFrames; ++i) { gl.NamedBufferStorage(ring[i], kRing, nullptr, bits); ring_at[i] = static_cast<std::byte *>(gl.MapNamedBufferRange(ring[i], 0, kRing, bits)); }
    gl.CreateSamplers(8, samplers);
    for (int i = 0; i < 8; ++i) {
        gl.SamplerParameteri(samplers[i], GL_TEXTURE_MIN_FILTER, i & 1 ? GL_LINEAR : GL_NEAREST); gl.SamplerParameteri(samplers[i], GL_TEXTURE_MAG_FILTER, i & 1 ? GL_LINEAR : GL_NEAREST);
        gl.SamplerParameteri(samplers[i], GL_TEXTURE_WRAP_S, i & 2 ? GL_CLAMP_TO_EDGE : GL_REPEAT); gl.SamplerParameteri(samplers[i], GL_TEXTURE_WRAP_T, i & 4 ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    }
    small_tex = make_texture(GL_RGBA8, 480, 272); gl.CreateFramebuffers(1, &small_fbo); gl.NamedFramebufferTexture(small_fbo, GL_COLOR_ATTACHMENT0, small_tex, 0);
    if (const char *t = std::getenv("SCE_GL_COMPARE")) compare = std::atoi(t);
    fixed_scale = settings().scale; fixed_aspect = settings().aspect;
    if (const char *t = std::getenv("SCE_GL_SCALE")) fixed_scale = std::clamp(std::atoi(t), 0, 8);
    if (compare > 0) fixed_scale = 1;
    const std::string card = reinterpret_cast<const char *>(gl.GetString(GL_RENDERER));
    for (const char *name : {"llvmpipe", "softpipe", "swrast", "SwiftShader"}) software = software || card.find(name) != std::string::npos;
    if (software) std::cerr << "[gl] no graphics card: the automatic resolution is the PSP's\n";
    int ww = 0, wh = 0; SDL_GL_GetDrawableSize(window, &ww, &wh); set_size(fixed_scale ? fixed_scale : software ? 1 : (wh + 271) / 272, shape(ww, wh));
    std::cerr << "[gl] " << card << ", " << px(480) << "x" << 272 * scale << "\n";
    return active = true;
}
void gl_set_size(int wanted, int aspect) { fixed_aspect = std::clamp(aspect, 0, 3); if (compare <= 0 && !std::getenv("SCE_GL_SCALE")) fixed_scale = std::clamp(wanted, 0, 8); }
float gl_wide() noexcept { return active ? wide : 1.0f; }
void gl_stop() noexcept { if (context) SDL_GL_DeleteContext(context); context = nullptr; active = false; }
bool gl_has_surface(std::uint32_t address) noexcept { int x, y; return (address & 0x0F000000u) == 0x04000000u && find_surface(address, x, y) != nullptr; }
unsigned gl_find_texture(std::uint64_t key, bool &check) {
    const auto it = textures.find(key); if (it == textures.end()) return 0u;
    check = it->second.list != list_number; it->second.frame = frame_number; return it->second.id;
}
bool gl_same_contents(std::uint64_t key, std::uint64_t contents) {
    Texture &t = textures[key]; if (t.contents != contents) return false;
    t.list = list_number; return true;
}
// The PSP's button symbols, by the picture they are in (hash of its pixels) and their place there. The symbols of
// what the player uses are drawn over them, see button_label().
struct Symbol { std::uint64_t sheet; float x, y, w, h; Button button; KeyStyle style = KeyStyle::Cap; };
constexpr std::uint64_t kSmallFont = 5904949801730377171u, kTextFont = 12709071318413116481u, kMenuFont = 6674031037712343741u, kLoading = 14431009904349751308u,
    kHud = 16292504309624318897u, kMenus = 17581727393785652268u, kLocks = 4690141699732445853u;
constexpr Symbol kSymbols[]{
    {kSmallFont, 55, 79, 12, 11, Button::Cross}, {kSmallFont, 71, 79, 12, 11, Button::Triangle}, {kSmallFont, 86, 79, 11, 11, Button::Circle}, {kSmallFont, 100, 79, 12, 11, Button::Square},
    {kTextFont, 27, 73, 17, 17, Button::Cross}, {kTextFont, 46, 73, 17, 17, Button::Triangle}, {kTextFont, 65, 73, 17, 17, Button::Circle}, {kTextFont, 84, 73, 17, 17, Button::Square},
    {kMenuFont, 86, 57, 13, 13, Button::Cross}, {kMenuFont, 100, 57, 13, 13, Button::Triangle}, {kMenuFont, 114, 57, 13, 13, Button::Circle}, {kMenuFont, 128, 57, 13, 13, Button::Square},
    {kLoading, 52, 9, 13, 13, Button::Cross},
    {kHud, 1, 141, 15, 15, Button::Cross}, {kHud, 19, 141, 15, 15, Button::Triangle}, {kHud, 37, 141, 15, 15, Button::Circle}, {kHud, 55, 141, 15, 15, Button::Square}, {kHud, 178, 23, 16, 16, Button::R},
    {kMenus, 1, 53, 24, 24, Button::Circle}, {kMenus, 27, 53, 24, 24, Button::Triangle}, {kMenus, 53, 53, 24, 24, Button::Cross}, {kMenus, 79, 53, 24, 24, Button::Square}, {kMenus, 105, 53, 24, 24, Button::Stick},     // the stick
    {kMenus, 131, 53, 24, 24, Button::Triangle, KeyStyle::GreenCap}, {kMenus, 157, 53, 24, 24, Button::Cross, KeyStyle::GreenCap}, {kMenus, 183, 53, 24, 24, Button::Square, KeyStyle::GreenCap},
    {kMenus, 239, 82, 17, 15, Button::L, KeyStyle::Letter}, {kMenus, 239, 97, 17, 15, Button::R, KeyStyle::Letter},
    {kMenus, 50, 112, 27, 8, Button::Start, KeyStyle::Label}, {kMenus, 132, 112, 27, 8, Button::Start, KeyStyle::Label}, {kMenus, 172, 112, 30, 8, Button::Select, KeyStyle::Label},
    {kLocks, 231, 43, 24, 24, Button::Circle}, {kLocks, 231, 69, 24, 24, Button::Triangle}, {kLocks, 231, 95, 24, 24, Button::Square}, {kLocks, 231, 121, 24, 24, Button::Cross}};
constexpr float kSpaceWidth = 1.4f;
struct Cell { float x, y, w, h, wider; };
std::map<unsigned, std::uint64_t> sheets; std::vector<Cell> cells; unsigned key_texture; Input key_input; int key_scale, key_w, key_h; enum { Plain, Over, OverMoved } drawing = Plain;
void note_sheet(unsigned id, std::uint64_t contents) {
    if (std::any_of(std::begin(kSymbols), std::end(kSymbols), [&](const Symbol &s) { return s.sheet == contents; })) sheets[id] = contents; else sheets.erase(id);
}
void make_keys() {      // at the size of the picture, so they stay sharp
    if (key_texture != 0u && key_scale == scale && key_input == input_in_use()) return;
    if (key_texture) gl.DeleteTextures(1, &key_texture);
    key_scale = scale; key_input = input_in_use(); key_w = 2048; key_h = 0; cells.clear(); int x = 1, y = 1, row = 0; std::vector<std::vector<std::uint8_t>> pictures;
    for (const Symbol &s : kSymbols) {
        const char *label = button_label(s.button); if (!label) label = "";
        const float wider = std::strcmp(label, "SPACE") == 0 ? kSpaceWidth : 1.0f; const int w = static_cast<int>(std::lround(s.w * wider * static_cast<float>(scale))), h = static_cast<int>(std::lround(s.h * static_cast<float>(scale)));
        if (x + w + 1 > key_w) { x = 1; y += row + 1; row = 0; }
        cells.push_back({static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), wider}); x += w + 1; row = std::max(row, h); key_h = y + row + 1;
        pictures.push_back(key_picture(label, s.w * wider, s.h, static_cast<float>(scale), s.style));
    }
    key_texture = make_texture(GL_RGBA8, key_w, key_h);
    for (std::size_t i = 0; i < cells.size(); ++i) gl.TextureSubImage2D(key_texture, 0, static_cast<int>(cells[i].x), static_cast<int>(cells[i].y), static_cast<int>(cells[i].w), static_cast<int>(cells[i].h), GL_RGBA, GL_UNSIGNED_BYTE, pictures[i].data());
}
void draw_keys(const GlState &g, const GlVertex *vertices, std::size_t count, bool moved) {
    if (compare > 0 || !g.texture || g.from_surface || count % 6u != 0u) return;
    const auto sheet = sheets.find(g.tex_id); if (sheet == sheets.end()) return;
    static std::vector<GlVertex> out; out.clear();
    for (std::size_t i = 0; i < count; i += 6u) {
        const GlVertex *q = vertices + i, *a = q, *b = q;       // the corners with the lowest and highest texture position
        for (std::size_t k = 1; k < 6u; ++k) { if (q[k].u + q[k].v < a->u + a->v) a = q + k; if (q[k].u + q[k].v > b->u + b->v) b = q + k; }
        if (a->q != 1.0f || b->q != 1.0f || b->u - a->u < 1.0f || b->v - a->v < 1.0f) continue;
        const float per_u = (b->x - a->x) / (b->u - a->u), per_v = (b->y - a->y) / (b->v - a->v);
        for (std::size_t n = 0; n < std::size(kSymbols); ++n) {
            const Symbol &s = kSymbols[n]; if (s.sheet != sheet->second || !button_label(s.button)) continue;
            float u0 = std::max(a->u, s.x), u1 = std::min(b->u, s.x + s.w), v0 = std::max(a->v, s.y), v1 = std::min(b->v, s.y + s.h);
            if (u1 - u0 < 1.5f || v1 - v0 < 1.5f) continue;
            make_keys(); const Cell &c = cells[n];
            if (u1 - u0 > s.w - 1.5f) { const float more = s.w * (c.wider - 1) / 2; u0 = s.x - more; u1 = s.x + s.w + more; }     // all of it: a wide key may stick out
            const auto corner = [&](float u, float v) {
                GlVertex p = *a; p.x = a->x + (u - a->u) * per_u; p.y = a->y + (v - a->v) * per_v;
                p.u = c.x + (u - (s.x - s.w * (c.wider - 1) / 2)) / (s.w * c.wider) * c.w; p.v = c.y + (v - s.y) / s.h * c.h;
                p.clamp[0] = c.x + 0.5f; p.clamp[1] = c.y + 0.5f; p.clamp[2] = c.x + c.w - 0.5f; p.clamp[3] = c.y + c.h - 0.5f; return p; };
            const GlVertex p00 = corner(u0, v0), p10 = corner(u1, v0), p01 = corner(u0, v1), p11 = corner(u1, v1);
            for (const GlVertex &p : {p00, p10, p11, p00, p11, p01}) out.push_back(p);
        }
    }
    if (out.empty()) return;
    GlState k = g; k.tex_id = key_texture; k.tex_width = static_cast<std::uint32_t>(key_w); k.tex_height = static_cast<std::uint32_t>(key_h); k.linear = k.clamp_u = k.clamp_v = true;
    drawing = moved ? OverMoved : Over; gl_draw(k, out.data(), out.size()); drawing = Plain;
}
unsigned gl_store_texture(std::uint64_t key, std::uint64_t contents, std::uint32_t w, std::uint32_t h, const void *rgba) {
    Texture &t = textures[key];
    if (t.id == 0u) { t.id = make_texture(GL_RGBA8, static_cast<int>(w), static_cast<int>(h)); t.bytes = w * h * 4u; texture_bytes += t.bytes; }
    gl.TextureSubImage2D(t.id, 0, 0, 0, static_cast<int>(w), static_cast<int>(h), GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (static const char *const folder = std::getenv("SCE_GL_TEXTURES"); folder) {     // every texture the game uses, as PAM pictures
        std::ofstream o(std::string(folder) + "/" + std::to_string(w) + "x" + std::to_string(h) + "_" + std::to_string(contents) + ".pam", std::ios::binary);
        o << "P7\nWIDTH " << w << "\nHEIGHT " << h << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n"; o.write(static_cast<const char *>(rgba), static_cast<std::streamsize>(w) * h * 4);
    }
    note_sheet(t.id, contents);
    t.contents = contents; t.list = list_number; t.frame = frame_number; return t.id;
}
GlListScope::GlListScope(const psprecomp::GuestMemory &memory) {
    if (!active) return;
    guest = &memory; ++list_number;
    for (auto &[base, s] : surfaces) take_guest_writes(base, s);
}
GlListScope::~GlListScope() { if (active && compare > 0) remember_guest(); }   // the CPU renderer drew there too
// Moves HUD and menu pieces from the PSP's 480:272 to the middle of a wide picture. Null if nothing has to change; may add to count.
const GlVertex *fit_wide(const GlState &g, const GlVertex *vertices, std::size_t &count) {
    if (g.kind == 0 || (g.kind == 1 && (g.clear || g.from_surface))) return nullptr;
    static std::vector<GlVertex> out; out.assign(vertices, vertices + count);
    const std::size_t group = g.kind != 3 && count % 6u == 0u ? 6u : count, all = count;
    for (std::size_t i = 0; i < all; i += group) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, u0 = 1e9f, u1 = -1e9f;
        for (std::size_t k = i; k < i + group; ++k) { const GlVertex &v = out[k]; x0 = std::min(x0, v.x); x1 = std::max(x1, v.x); y0 = std::min(y0, v.y); y1 = std::max(y1, v.y); u0 = std::min(u0, v.u); u1 = std::max(u1, v.u); }
        const bool at_left = x0 < 0.5f, at_right = x1 > 479.5f, plain = !g.texture || u1 - u0 < 2.5f;
        if (g.kind != 3 && at_left && at_right) {
            if (plain) continue;        // bars and backgrounds that look the same all along use the whole width
            if (g.kind == 1 && !g.clamp_u && u1 - u0 > static_cast<float>(g.tex_width)) {     // the grain in the goggles' picture: more of it, not wider
                const float middle = (u0 + u1) * 0.5f;
                for (std::size_t k = i; k < i + group; ++k) { GlVertex &v = out[k]; v.u = middle + (v.u - middle) * wide; v.clamp[0] = -1e9f; v.clamp[2] = 1e9f; }
                continue;
            }
        }
        // Large pieces that end at the PSP's edge (the scope's dark surround, the backdrop of the menu's logo) go on to the window's edge.
        const bool extend = g.kind == 2 && group == 6u && !plain && at_left != at_right && x1 - x0 >= 100.0f && y1 - y0 >= 20.0f;
        for (std::size_t k = i; extend && k < i + group; ++k) {
            GlVertex v = out[k]; const float edge = at_left ? x0 : x1; float at_edge = v.u;
            for (std::size_t j = i; j < i + group; ++j) if (out[j].x == edge) at_edge = out[j].u;
            const bool here = v.x == edge; v.u = at_edge <= (u0 + u1) * 0.5f ? at_edge + 1.0f : at_edge - 1.0f;
            v.x = here ? hud(edge) : at_left ? 0.0f : 480.0f; out.push_back(v);
        }
        for (std::size_t k = i; k < i + group; ++k) out[k].x = hud(out[k].x);
    }
    count = out.size(); return out.data();
}
void gl_draw(const GlState &g, const GlVertex *vertices, std::size_t count) {
    if (count == 0u || g.fb_stride == 0u) return;
    if (g.texture && !g.from_surface && g.tex_id == 0u) { tell("a texture could not be read"); return; }
    int tx = 0, ty = 0, sx = 0, sy = 0;
    Surface &target = target_surface(g, tx, ty);
    const GlVertex *const moved = drawing != Plain ? (drawing == OverMoved ? vertices : nullptr) : wide > 1.0f && target.screen ? fit_wide(g, vertices, count) : nullptr;
    if (step_state == 1) {
        step_check(); ++step_draw; char t[400]; const GlVertex &v = vertices[0], &e = vertices[count > 2 ? 2 : 0];
        std::snprintf(t, sizeof t, "#%d kind %d fb %x+%d fmt %u n %zu clear %d%d%d tex %d surf %d at %x fmt %u %ux%u lin %d fn %u a%d d%d blend %d %u/%u/%u fix %x %x at %d %u %u z %d%d%u scis %d,%d-%d,%d xy %.1f,%.1f-%.1f,%.1f uv %.1f,%.1f-%.1f,%.1f col %x clut %u&%x|%x",
            step_draw, g.kind, g.fb, tx, g.fb_format, count, g.clear, g.clear_color, g.clear_alpha, g.texture, g.from_surface, g.tex_address, g.tex_format, g.tex_width, g.tex_height, g.linear, g.texture_func, g.texture_alpha, g.texture_double,
            g.blend, g.equation, g.source, g.dest, g.fix_source, g.fix_dest, g.alpha_test, g.alpha_func, g.alpha_ref, g.depth_test, g.depth_write, g.depth_func, g.x0, g.y0, g.x1, g.y1, v.x, v.y, e.x, e.y, v.u, v.v, e.u, e.v, v.rgba, g.clut_shift, g.clut_mask, g.clut_start);
        step_text = t; for (auto &[base, o] : surfaces) if (&o == &target) step_base = base;
    }
    // Without depth the attachment goes too: it would limit drawing to the smaller of the two sizes.
    const bool depth = g.depth_stride != 0u && (g.clear ? g.clear_depth : g.depth_test || g.depth_write);
    if (depth) attach_depth(target, g.depth, g.depth_stride);
    else if (target.depth != ~0ull && (target.depth & 0xFFFFFFFFu) < target.stride) { gl.NamedFramebufferTexture(target.fbo, GL_DEPTH_ATTACHMENT, 0, 0); target.depth = ~0ull; }
    Block b{}; Surface *from = nullptr;
    if (g.texture && g.from_surface && (from = find_surface(g.tex_address, sx, sy)) != nullptr) {
        unsigned read = from->color;
        if (from == &target) {                              // drawing onto the picture being read: read a copy
            const int w = px(static_cast<int>(from->stride)), h = static_cast<int>(from->rows) * scale;
            if (snapshot == 0u || snapshot_w != from->stride) { if (snapshot) gl.DeleteTextures(1, &snapshot); snapshot = make_texture(GL_RGBA8, w, h); snapshot_w = from->stride; }
            gl.CopyImageSubData(from->color, GL_TEXTURE_2D, 0, 0, 0, 0, snapshot, GL_TEXTURE_2D, 0, 0, 0, 0, w, h, 1); read = snapshot;
        }
        gl.BindTextureUnit(1, read); gl.BindTextureUnit(2, g.clut_id);
        if (g.tex_format == 4u || g.tex_format == 5u || g.tex_format > 7u) tell("a picture read back as texture format " + std::to_string(g.tex_format));
    } else if (g.texture) { gl.BindTextureUnit(0, g.tex_id); gl.BindSampler(0, samplers[(g.linear ? 1 : 0) | (g.clamp_u ? 2 : 0) | (g.clamp_v ? 4 : 0)]); }
    rgba_floats(g.fix_source, b.fix_source); rgba_floats(g.fix_dest, b.fix_dest); rgba_floats(g.texture_env, b.env); rgba_floats(g.fog_color, b.fog);
    const auto four = [](std::int32_t *d, std::uint32_t p, std::uint32_t q, std::uint32_t r, std::uint32_t s) { d[0] = static_cast<int>(p); d[1] = static_cast<int>(q); d[2] = static_cast<int>(r); d[3] = static_cast<int>(s); };
    four(b.tex, g.texture ? (from ? 2u : 1u) : 0u, g.texture_func, g.texture_alpha, g.texture_double);
    four(b.alpha, g.alpha_test, g.alpha_func, g.alpha_ref, g.alpha_mask); four(b.blend, g.blend && g.equation < 3u, g.source, g.dest, g.equation);
    four(b.clut, g.clut_shift, g.clut_mask, g.clut_start, g.clut_wrap); four(b.mode, g.clear, g.fog, from ? from->format : 0u, g.tex_format);
    four(b.wrap, g.clamp_u, g.clamp_v, g.linear, 0u); four(b.size, g.tex_width, g.tex_height, static_cast<std::uint32_t>(scale), static_cast<std::uint32_t>(across));
    four(b.origin, static_cast<std::uint32_t>(sx), static_cast<std::uint32_t>(sy), g.fb_format, 0u);
    b.target[0] = static_cast<float>(tx); b.target[1] = static_cast<float>(ty); b.target[2] = static_cast<float>(target.stride); b.target[3] = static_cast<float>(target.rows);

    const std::size_t bytes = count * sizeof(GlVertex);
    if (ring_used + bytes + sizeof(Block) + 512u > kRing) next_ring();
    if (bytes + sizeof(Block) + 512u > kRing) return;
    std::memcpy(ring_at[ring_now] + ring_used, &b, sizeof b); gl.BindBufferRange(GL_UNIFORM_BUFFER, 0, ring[ring_now], static_cast<GLintptr>(ring_used), sizeof b);
    ring_used += (sizeof b + 255u) & ~std::size_t{255u};
    std::memcpy(ring_at[ring_now] + ring_used, moved ? moved : vertices, bytes); gl.VertexArrayVertexBuffer(vao, 0, ring[ring_now], static_cast<GLintptr>(ring_used), sizeof(GlVertex));
    ring_used = (ring_used + bytes + 255u) & ~std::size_t{255u};

    gl.BindFramebuffer(GL_FRAMEBUFFER, target.fbo); gl.UseProgram(program); gl.BindVertexArray(vao);
    gl.Viewport(0, 0, px(static_cast<int>(target.stride)), static_cast<int>(target.rows) * scale);
    int left = px(g.x0 + tx), right = px(g.x1 + 1 + tx);
    if (moved && g.kind >= 2 && (g.x0 > 0 || g.x1 < 479)) { left = static_cast<int>(std::lround(hud(static_cast<float>(g.x0)) * static_cast<float>(across) / 8.0f)); right = static_cast<int>(std::lround(hud(static_cast<float>(g.x1 + 1)) * static_cast<float>(across) / 8.0f)); }
    gl.Enable(GL_SCISSOR_TEST); gl.Scissor(left, (g.y0 + ty) * scale, std::max(0, right - left), std::max(0, g.y1 - g.y0 + 1) * scale);
    // Depth. The PSP writes depth even with the test off.
    const bool z_write = depth && (g.clear ? g.clear_depth : g.depth_write), z_test = depth && !g.clear && g.depth_test;
    static constexpr GLenum compares[8]{GL_NEVER, GL_ALWAYS, GL_EQUAL, GL_NOTEQUAL, GL_LESS, GL_LEQUAL, GL_GREATER, GL_GEQUAL};
    if (z_write || z_test) { gl.Enable(GL_DEPTH_TEST); gl.DepthFunc(z_test ? compares[g.depth_func & 7u] : GL_ALWAYS); gl.DepthMask(z_write); }
    else gl.Disable(GL_DEPTH_TEST);
    // Colour. 565 pictures have no alpha and always read as opaque.
    const std::uint32_t m = g.clear ? 0u : g.write_mask;
    const auto channel = [&](int i) { const std::uint32_t v = (m >> (i * 8)) & 255u; if (v != 0u && v != 255u) tell("partly masked colours"); return v != 255u; };
    const bool rgb = !g.clear || g.clear_color, a = (!g.clear || g.clear_alpha) && g.fb_format != 0u;
    gl.ColorMask(rgb && channel(0), rgb && channel(1), rgb && channel(2), a && channel(3));
    if (g.blend && !g.clear) {
        static constexpr GLenum equations[8]{GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX, GL_FUNC_ADD, GL_FUNC_ADD, GL_FUNC_ADD};
        if (g.equation == 5u || g.source == 8u || g.source == 9u || (g.dest >= 8u && g.dest != 10u)) tell("blend mode " + std::to_string(g.equation) + "/" + std::to_string(g.source) + "/" + std::to_string(g.dest));
        // Factors made from the source or a fixed colour are worked out in the shader; the rest need the picture.
        const auto src = [&](bool alpha) -> GLenum { switch (g.source) { case 0: return alpha ? GL_DST_ALPHA : GL_DST_COLOR; case 1: return alpha ? GL_ONE_MINUS_DST_ALPHA : GL_ONE_MINUS_DST_COLOR;
            case 4: return GL_DST_ALPHA; case 5: return GL_ONE_MINUS_DST_ALPHA; default: return GL_ONE; } };
        const auto dst = [&](bool alpha) -> GLenum { return g.dest == 4u ? GL_DST_ALPHA : g.dest == 5u ? GL_ONE_MINUS_DST_ALPHA : alpha ? GL_SRC1_ALPHA : GL_SRC1_COLOR; };
        gl.Enable(GL_BLEND); gl.BlendEquation(equations[g.equation & 7u]); gl.BlendFuncSeparate(src(false), dst(false), src(true), dst(true));
    } else gl.Disable(GL_BLEND);
    gl.DrawArrays(GL_TRIANGLES, 0, static_cast<int>(count));
    if (drawing == Plain) draw_keys(g, moved ? moved : vertices, count, moved != nullptr);
}
bool gl_present_surface(std::uint32_t address) {
    int x = 0, y = 0; Surface *s = (address & 0x0F000000u) == 0x04000000u ? find_surface(address, x, y) : nullptr;
    if (!s) return false;
    show(s->fbo, px(x), y * scale, px(480), 272 * scale, wide * 480.0f / 272.0f); return true;
}
void gl_present_rgba(std::span<const std::byte> rgba, std::uint32_t w, std::uint32_t h) {
    if (upload == 0u || upload_w != w || upload_h != h) {
        if (upload) { gl.DeleteTextures(1, &upload); gl.DeleteFramebuffers(1, &upload_fbo); }
        upload = make_texture(GL_RGBA8, static_cast<int>(w), static_cast<int>(h)); upload_w = w; upload_h = h;
        gl.CreateFramebuffers(1, &upload_fbo); gl.NamedFramebufferTexture(upload_fbo, GL_COLOR_ATTACHMENT0, upload, 0);
    }
    gl.TextureSubImage2D(upload, 0, 0, 0, static_cast<int>(w), static_cast<int>(h), GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    show(upload_fbo, 0, 0, static_cast<int>(w), static_cast<int>(h), static_cast<float>(w) / static_cast<float>(h));
}
bool gl_read_native(std::uint32_t address, std::vector<std::uint8_t> &rgba) {
    int x = 0, y = 0; Surface *s = (address & 0x0F000000u) == 0x04000000u ? find_surface(address, x, y) : nullptr;
    if (!s) return false;
    gl.Disable(GL_SCISSOR_TEST); gl.ColorMask(1, 1, 1, 1);
    gl.BlitNamedFramebuffer(s->fbo, small_fbo, px(x), y * scale, px(x + 480), (y + 272) * scale, 0, 0, 480, 272, GL_COLOR_BUFFER_BIT, scale == 1 ? GL_NEAREST : GL_LINEAR);
    rgba.resize(480u * 272u * 4u); gl.BindFramebuffer(GL_READ_FRAMEBUFFER, small_fbo); gl.ReadPixels(0, 0, 480, 272, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    return true;
}
void gl_vblank(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint64_t vblank) {
    if (!active) return;
    static const char *shots = std::getenv("SCE_GL_SHOTS"), *dump = std::getenv("PSPRECOMP_FRAME_DUMP_DIR");
    static const char *step = std::getenv("SCE_GL_STEP");
    if (step) { const auto first = std::strtoull(step, nullptr, 10); if (step_state == 1) step_check(); step_state = vblank >= first && vblank < first + 2u ? 1 : 0; }
    if (const unsigned e = gl.GetError()) tell("error " + std::to_string(e));
    guest = &memory; for (auto &[base, o] : surfaces) take_guest_writes(base, o);
    int x = 0, y = 0; Surface *s = (address & 0x0F000000u) == 0x04000000u ? find_surface(address, x, y) : nullptr;
    if (!s) return;
    static std::vector<std::uint8_t> mine;
    if (dump && compare <= 0 && gl_read_native(address, mine) && s->bpp == 2u && s->format == 0u) {     // the frame dumper reads PSP memory
        for (std::uint32_t r = 0; r < 272u; ++r) for (std::uint32_t c = 0; c < 480u; ++c) {
            const std::uint8_t *p = &mine[(r * 480u + c) * 4u];
            memory.store16(address + (r * s->stride + c) * 2u, static_cast<std::uint16_t>((p[0] >> 3) | ((p[1] >> 2) << 5) | ((p[2] >> 3) << 11)));
        }
        remember_guest();
    }
    static const int every = [] { const char *t = std::getenv("SCE_GL_SHOT_EVERY"); return t ? std::max(1, std::atoi(t)) : 60; }();
    const auto save = [&](const std::string &name, int w, int h, const std::vector<std::uint8_t> &rgb) {
        std::ofstream o(std::string(shots) + "/" + name, std::ios::binary); o << "P6\n" << w << " " << h << "\n255\n"; o.write(reinterpret_cast<const char *>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    };
    char name[64];
    if (shots && compare <= 0 && vblank % static_cast<unsigned>(every) == 0u) {                          // full-size picture
        const int w = px(480), h = 272 * scale; std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * h * 3u);
        gl.PixelStorei(GL_PACK_ALIGNMENT, 1); gl.BindFramebuffer(GL_READ_FRAMEBUFFER, s->fbo); gl.ReadPixels(px(x), y * scale, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        std::snprintf(name, sizeof name, "gl_%06llu.ppm", static_cast<unsigned long long>(vblank)); save(name, w, h, rgb);
    }
    if (compare > 0 && vblank % static_cast<unsigned>(compare) == 0u && gl_read_native(address, mine)) {
        const auto cpu = decode_framebuffer_rgba(memory, FramebufferDescription{address, 480u, 272u, s->stride, s->format});
        std::uint64_t sum = 0, light = 0; std::int64_t bias[3]{}; std::uint32_t off = 0, far = 0; std::vector<std::uint8_t> rgb(480u * 3u * 272u * 3u);
        for (std::uint32_t i = 0; i < 480u * 272u; ++i) {
            int worst = 0;
            for (std::uint32_t c = 0; c < 3u; ++c) {
                const int p = static_cast<int>(cpu[i * 4u + c]), q = mine[i * 4u + c], d = std::abs(p - q);
                sum += static_cast<unsigned>(d); bias[c] += q - p; light += static_cast<unsigned>(p); worst = std::max(worst, d);
                const std::uint32_t at = i / 480u * 1440u + i % 480u;
                rgb[at * 3u + c] = static_cast<std::uint8_t>(p); rgb[(at + 480u) * 3u + c] = static_cast<std::uint8_t>(q); rgb[(at + 960u) * 3u + c] = static_cast<std::uint8_t>(std::min(255, d * 4));
            }
            off += worst > 24; far += worst > 64;
        }
        const double n = 480.0 * 272.0;
        std::fprintf(stderr, "[gl-compare] vblank=%llu mean=%.2f off=%.2f%% far=%.2f%% light=%.0f bias=%+.1f,%+.1f,%+.1f\n", static_cast<unsigned long long>(vblank), sum / n / 3, off / n * 100, far / n * 100, light / n / 3, bias[0] / n, bias[1] / n, bias[2] / n);
        if (shots) { std::snprintf(name, sizeof name, "cmp_%06llu.ppm", static_cast<unsigned long long>(vblank)); save(name, 1440, 272, rgb); }
    }
}
}
