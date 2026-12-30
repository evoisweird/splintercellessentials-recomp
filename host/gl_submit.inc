// Included by base/ge_renderer.cpp, inside its unnamed namespace: turns prepared primitives into GlState + GlVertex.
std::uint64_t gl_hash(const std::uint8_t *p, std::size_t n) noexcept {
    std::uint64_t h[4]{0x9E3779B97F4A7C15ull, 0xD6E8FEB86659FD93ull, 0xC2B2AE3D27D4EB4Full, 0x165667B19E3779F9ull};
    std::size_t i = 0;
    for (; i + 32u <= n; i += 32u)
        for (int k = 0; k < 4; ++k) {
            std::uint64_t w; std::memcpy(&w, p + i + k * 8, 8u);
            h[k] = std::rotl(h[k] ^ (w * 0x9FB21C651E98DF25ull), 29) * 0xD6E8FEB86659FD93ull;
        }
    std::uint64_t r = n;
    for (; i < n; ++i) r = (r ^ p[i]) * 1099511628211ull;
    for (const std::uint64_t x : h) r = std::rotl(r ^ x, 23) * 0x9E3779B97F4A7C15ull;
    return r ? r : 1u;
}
std::uint64_t gl_mix(std::uint64_t h, std::uint64_t v) noexcept { return std::rotl(h ^ (v * 0x9FB21C651E98DF25ull), 27) * 0xD6E8FEB86659FD93ull; }
// Bytes the texture occupies, for noticing changes.
std::size_t gl_texture_bytes(const TextureSetup &t) noexcept {
    const std::size_t w = t.buffer_width, h = (t.height + 7u) & ~7u;
    static constexpr std::uint8_t bits[16]{16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8, 0, 0, 0, 0, 0};
    std::size_t row = (w * bits[t.format & 15u] + 7u) / 8u;
    if (t.swizzled) row = (row + 15u) & ~std::size_t{15u};
    return row * h;
}
unsigned gl_clut(const psprecomp::GuestMemory &, const TextureSetup &t) {
    if (t.clut_pixels == nullptr) return 0u;
    const std::uint32_t n = t.clut_wrap_mask + 1u;
    const std::uint64_t contents = gl_hash(t.clut_pixels, n * t.clut_entry_bytes), key = gl_mix(contents, 0xC1070000u + t.clut_format);
    bool check = false;
    if (const unsigned id = gl_find_texture(key, check)) return id;
    std::vector<Color> colors(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint8_t *e = t.clut_pixels + i * t.clut_entry_bytes;
        colors[i] = t.clut_format == 3u ? unpack32(load_le32(e)) : unpack16(load_le16(e), t.clut_format);
    }
    return gl_store_texture(key, contents, n, 1u, colors.data());
}
unsigned gl_texture(const psprecomp::GuestMemory &memory, const TextureSetup &t) {
    std::uint64_t key = gl_mix(t.base, (std::uint64_t{t.width} << 40u) | (std::uint64_t{t.height} << 20u) | t.buffer_width);
    key = gl_mix(key, (t.format << 1u) | (t.swizzled ? 1u : 0u));
    if (t.format >= 4u && t.format <= 7u && t.clut_pixels != nullptr) {
        key = gl_mix(key, (std::uint64_t{t.clut_shift} << 40u) | (std::uint64_t{t.clut_mask} << 24u) | (t.clut_start << 4u) | t.clut_format);
        // Only the colours this texture can reach.
        const std::uint32_t first = t.clut_start & t.clut_wrap_mask, reach = t.format == 4u ? std::min(t.clut_mask, 15u) : t.clut_mask;
        const std::uint32_t last = std::min(first | reach, t.clut_wrap_mask);
        key = gl_mix(key, gl_hash(t.clut_pixels + first * t.clut_entry_bytes, (last - first + 1u) * t.clut_entry_bytes));
    }
    bool check = false;
    const unsigned known = gl_find_texture(key, check);
    if (known != 0u && !check) return known;
    const std::size_t bytes = gl_texture_bytes(t);
    const std::uint8_t *pixels = memory.raw_pointer(t.base, bytes);
    const std::uint64_t contents = pixels != nullptr ? gl_hash(pixels, bytes) : 1u;
    if (known != 0u && gl_same_contents(key, contents)) return known;
    static thread_local std::vector<std::byte> rgba;
    rgba.resize(static_cast<std::size_t>(t.width) * t.height * 4u);
    if (!decode_texture_rgba_into(memory, t, rgba)) return 0u;
    return gl_store_texture(key, contents, t.width, t.height, rgba.data());
}
int gl_kind;   // of the primitive being drawn, see GlState
// The game's main view is widened for wide windows (main.cpp). A 3D view that still has the PSP's shape belongs to the HUD.
int gl_projection_kind(const GeTransformState &t) noexcept {
    if (t.projection[15] != 0.0f) return 2;
    return gl_wide() > 1.0f && std::fabs(std::fabs(t.projection[0]) * 480.0f - std::fabs(t.projection[5]) * 272.0f) < 0.001f * std::fabs(t.projection[5]) * 272.0f ? 3 : 0;
}
bool gl_state(const psprecomp::GuestMemory &memory, const FragmentSetup &s, GlState &g) {
    if (!s.valid) return false;
    g.kind = gl_kind;
    const auto pack = [](Color c) { return std::bit_cast<std::uint32_t>(c); };
    g.fb = s.framebuffer_base & 0x1FFFFFu; g.fb_stride = s.framebuffer_stride; g.fb_format = s.framebuffer_format;
    g.depth = s.depth_base & 0x1FFFFFu; g.depth_stride = s.depth_stride; g.write_mask = s.write_mask;
    g.x0 = s.scissor_x0; g.y0 = s.scissor_y0; g.x1 = std::min<int>(s.scissor_x1, static_cast<int>(s.framebuffer_stride) - 1); g.y1 = s.scissor_y1;
    g.clear = s.clear_mode; g.clear_color = s.clear_color; g.clear_alpha = s.clear_alpha; g.clear_depth = s.clear_depth;
    g.depth_test = s.depth_test_enabled; g.depth_write = s.depth_write_enabled; g.depth_func = s.depth_function;
    if (s.clear_mode) return true;
    g.blend = s.blend_enabled; g.equation = s.blend_equation; g.source = s.blend_source_factor; g.dest = s.blend_dest_factor;
    g.fix_source = pack(s.blend_fix_source); g.fix_dest = pack(s.blend_fix_dest);
    g.alpha_test = s.alpha_test_enabled; g.alpha_func = s.alpha_function; g.alpha_ref = s.alpha_reference; g.alpha_mask = s.alpha_mask;
    g.fog = s.fog_enabled; g.fog_color = pack(s.fog_color);
    if (!s.texture_enabled) return true;
    const TextureSetup &t = s.texture;
    g.texture = true; g.texture_func = s.texture_function; g.texture_env = pack(s.texture_env);
    g.texture_alpha = s.texture_use_alpha; g.texture_double = s.texture_double_color;
    g.linear = t.linear; g.clamp_u = t.clamp_u; g.clamp_v = t.clamp_v;
    g.tex_address = t.base; g.tex_width = t.width; g.tex_height = t.height; g.tex_format = t.format;
    g.clut_shift = t.clut_shift; g.clut_mask = t.clut_mask; g.clut_start = t.clut_start & t.clut_wrap_mask; g.clut_wrap = t.clut_wrap_mask;
    g.from_surface = gl_has_surface(t.base);
    if (g.from_surface) { if (t.format == 6u || t.format == 7u) g.clut_id = gl_clut(memory, t); }
    else g.tex_id = gl_texture(memory, t);
    return true;
}
GlVertex gl_vertex(const Vertex &v, Color c) noexcept {
    return {v.x, v.y, v.z, v.inv_w, v.u, v.v, v.q, v.fog_factor, std::bit_cast<std::uint32_t>(c)};
}
void gl_submit_triangles(const psprecomp::GuestMemory &memory, const FragmentSetup &setup, const std::vector<PreparedScreenTriangle> &triangles) {
    GlState state;
    if (!gl_state(memory, setup, state)) return;
    static thread_local std::vector<GlVertex> out;
    out.clear(); out.reserve(triangles.size() * 3u);
    for (const PreparedScreenTriangle &t : triangles)
        for (const Vertex *v : {&t.a, &t.b, &t.c}) out.push_back(gl_vertex(*v, t.flat_shading ? t.provoking_color : v->color));
    gl_draw(state, out.data(), out.size());
}
void gl_submit_rectangle(const psprecomp::GuestMemory &memory, const FragmentSetup &setup, const Vertex &a, const Vertex &b) {
    GlState state;
    if (!gl_state(memory, setup, state)) return;
    // The PSP covers whole pixels from ceil(min) up to ceil(max); texture positions still follow the exact corners.
    const float x0 = std::ceil(std::min(a.x, b.x)), x1 = std::ceil(std::max(a.x, b.x));
    const float y0 = std::ceil(std::min(a.y, b.y)), y1 = std::ceil(std::max(a.y, b.y));
    if (!(x0 < x1) || !(y0 < y1)) return;
    const float dx = b.x - a.x, dy = b.y - a.y;
    const auto corner = [&](float x, float y) {
        const float tx = dx == 0.0f ? 0.0f : (x - a.x) / dx, ty = dy == 0.0f ? 0.0f : (y - a.y) / dy, m = (tx + ty) * 0.5f;
        GlVertex v{x, y, a.z + (b.z - a.z) * m, 1.0f, a.u + (b.u - a.u) * tx, a.v + (b.v - a.v) * ty,
                   a.q + (b.q - a.q) * m, b.fog_factor, std::bit_cast<std::uint32_t>(b.color)};
        // Larger pictures sample between PSP pixels; never go past what the outermost PSP pixels would read.
        const auto range = [](float p, float q, float &low, float &high) { low = std::min(p, q) - 0.001f; high = std::max(p, q) + 0.001f; };
        const auto u = [&](float at) { return dx == 0.0f ? a.u : a.u + (b.u - a.u) * (at - a.x) / dx; };
        const auto w = [&](float at) { return dy == 0.0f ? a.v : a.v + (b.v - a.v) * (at - a.y) / dy; };
        if (!state.from_surface && a.q == 1.0f && b.q == 1.0f) {
            range(u(x0 + 0.5f), u(x1 - 0.5f), v.clamp[0], v.clamp[2]); range(w(y0 + 0.5f), w(y1 - 0.5f), v.clamp[1], v.clamp[3]);
        }
        return v;
    };
    const GlVertex p00 = corner(x0, y0), p10 = corner(x1, y0), p01 = corner(x0, y1), p11 = corner(x1, y1);
    const GlVertex out[6]{p00, p10, p11, p00, p11, p01};
    gl_draw(state, out, 6u);
}
// Lines and points as strips one PSP pixel wide.
void gl_submit_line(const psprecomp::GuestMemory &memory, const FragmentSetup &setup, Vertex a, Vertex b, bool flat) {
    GlState state;
    if (!gl_state(memory, setup, state)) return;
    const bool wide = std::fabs(b.x - a.x) >= std::fabs(b.y - a.y);
    const float ox = wide ? 0.0f : 0.5f, oy = wide ? 0.5f : 0.0f;
    if (a.x == b.x && a.y == b.y) { a.x = std::floor(a.x); b.x = a.x + 1.0f; a.y = b.y = std::floor(a.y) + 0.5f; }
    const auto at = [&](const Vertex &v, float s) { GlVertex g = gl_vertex(v, flat ? b.color : v.color); g.x += ox * s; g.y += oy * s; return g; };
    const GlVertex out[6]{at(a, -1), at(a, 1), at(b, 1), at(a, -1), at(b, 1), at(b, -1)};
    gl_draw(state, out, 6u);
}
