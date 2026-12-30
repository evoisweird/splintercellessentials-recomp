// Splinter Cell Essentials: system calls the GTA host did not need.
// Included at the end of vcs_profile.cpp so it can reach the thread/file tables.
#include <ctime>
namespace vcs {
static std::string sce_cwd = "/";

// UMD names are upper case; the game asks for them in any case, and may use
// paths relative to sceIoChdir.
static std::filesystem::path sce_resolve(const psprecomp::Runtime &runtime, const std::string &psp_path) {
    if (psp_path.rfind("host0:", 0) == 0) return "/nonexistent/host0";
    std::string path = psp_path;
    // The game's own file index relies on "/X" resolving below the chdir folder.
    if (path.find(':') == std::string::npos)
        path = sce_cwd + "/" + path;
    const auto wanted = runtime.translate_path(path);
    std::error_code ec;
    if (std::filesystem::exists(wanted, ec)) return wanted;
    const auto root = runtime.translate_path("disc0:/");
    std::filesystem::path at = root;
    const auto lower = [](std::string t) { for (char &c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return t; };
    for (const auto &part : wanted.lexically_relative(root)) {
        if (part.empty() || part == ".") continue;
        auto next = at / part;
        if (!std::filesystem::exists(next, ec))
            for (std::filesystem::directory_iterator it(at, ec), end; !ec && it != end; it.increment(ec))
                if (lower(it->path().filename().string()) == lower(part.string())) { next = it->path(); break; }
        at = next;
    }
    // Sound streams past the end of a truncated dump: silent files of the right size.
    if (!std::filesystem::exists(at, ec)) {
        std::string name = at.filename().string();
        for (char &c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const auto standin = std::filesystem::path("standins") / name;
        if (name.size() > 4u && name.ends_with(".SS4") && std::filesystem::exists(standin, ec)) return standin;
    }
    return at;
}

static bool sce_trace() { static const bool on = std::getenv("SCE_TRACE") != nullptr; return on; }

static std::string sce_format(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, unsigned reg) {
    const std::string f = rt.memory().read_c_string(ctx.gpr[reg], 4096u);
    std::string out; ++reg; std::uint32_t stack = ctx.gpr[29];
    const auto next = [&]() -> std::uint32_t {
        if (reg < 12u) return ctx.gpr[reg++];
        const std::uint32_t v = rt.memory().load32(stack); stack += 4u; return v; };
    for (std::size_t i = 0; i < f.size(); ++i) {
        if (f[i] != '%') { out += f[i]; continue; }
        std::string spec = "%";
        while (++i < f.size() && std::strchr("-+ #0123456789.lhz", f[i])) if (!std::strchr("lhz", f[i])) spec += f[i];
        if (i >= f.size()) break;
        char buffer[512]; const char c = f[i];
        if (c == '%') { out += '%'; continue; }
        if (c == 's') { const auto p = next(); const std::string t = p ? rt.memory().read_c_string(p, 1024u) : "(null)";
            std::snprintf(buffer, sizeof buffer, (spec + "s").c_str(), t.c_str()); }
        else if (std::strchr("fgeFGE", c)) { if (reg & 1u) ++reg; std::uint64_t v = next(); v |= std::uint64_t{next()} << 32u;
            std::snprintf(buffer, sizeof buffer, (spec + c).c_str(), std::bit_cast<double>(v)); }
        else std::snprintf(buffer, sizeof buffer, (spec + (c == 'p' ? 'x' : c)).c_str(), next());
        out += buffer;
    }
    return out;
}

std::string sce_format_public(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, unsigned reg) { return sce_format(rt, ctx, reg); }

struct SceAsync { std::int64_t result{}; bool pending{}; bool close{}; };
static std::unordered_map<std::int32_t, SceAsync> sce_async;

void sce_install(psprecomp::Runtime &runtime) {
    using RT = psprecomp::Runtime; using CTX = psprecomp::AllegrexContext;
    const auto constant = [&](const char *lib, std::uint32_t nid, std::uint32_t value) {
        runtime.register_hle(lib, nid, [value](RT &, CTX &ctx) { ctx.set_gpr(2, value); }); };
    constant("scePower", 0x843FBF43u, 0u); constant("scePower", 0xB8D7B3FBu, 0u); constant("scePower", 0xFDB5BFE9u, 222u);
    constant("Kernel_Library", 0x092968F4u, 1u); constant("Kernel_Library", 0x5F10D406u, 0u);
    constant("StdioForUser", 0x172D316Eu, 0u); constant("StdioForUser", 0xA6BAB2E9u, 1u); constant("StdioForUser", 0xF78BA90Au, 2u);
    constant("ModuleMgrForUser", 0xD8B73127u, 1u); constant("ModuleMgrForUser", 0xF0A26395u, 1u);
    constant("sceDisplay", 0x7ED59BC4u, 0u);
    constant("sceGe_user", 0x4C06E472u, 0u); constant("sceGe_user", 0xB448EC0Du, 0u);
    runtime.register_hle("ModuleMgrForUser", 0xD675EBB8u, [](RT &rt, CTX &) { rt.stop("game unloaded itself"); });
    runtime.register_hle("LoadExecForUser", 0x05572A5Fu, [](RT &rt, CTX &) { rt.stop("game called sceKernelExitGame"); });
    runtime.register_hle("ModuleMgrForUser", 0x977DE386u, [](RT &rt, CTX &ctx) {
        const std::string path = rt.memory().read_c_string(ctx.gpr[4], 1024u);
        std::cerr << "[module] load " << path << "\n";
        if (!std::filesystem::is_regular_file(sce_resolve(rt, path))) { ctx.set_gpr(2, 0x80010002u); return; }
        const auto uid = next_module_uid++; loaded_modules.emplace(uid, false);
        ctx.set_gpr(2, static_cast<std::uint32_t>(uid)); });
    runtime.register_hle("SysMemUserForUser", 0x13A5ABEFu, [](RT &rt, CTX &ctx) {
        std::cerr << "[game] " << sce_format(rt, ctx, 4u); ctx.set_gpr(2, 0u); });
    runtime.register_hle("sceRtc", 0x57726BC1u, [](RT &, CTX &ctx) {
        std::tm t{}; t.tm_year = static_cast<int>(ctx.gpr[4]) - 1900; t.tm_mon = static_cast<int>(ctx.gpr[5]) - 1;
        t.tm_mday = static_cast<int>(ctx.gpr[6]); t.tm_hour = 12; std::mktime(&t);
        ctx.set_gpr(2, static_cast<std::uint32_t>(t.tm_wday)); });
    runtime.register_hle("sceUtility", 0xA5DA2406u, [](RT &rt, CTX &ctx) {
        const std::uint32_t id = ctx.gpr[4], out = ctx.gpr[5];
        if (!rt.memory().contains(out, 4u)) { ctx.set_gpr(2, 0x80110103u); return; }
        rt.memory().store32(out, id == 8u ? 1u : 0u); // language: English; everything else: default
        ctx.set_gpr(2, 0u); });
    runtime.register_hle("sceDmac", 0x617F3FE6u, [](RT &rt, CTX &ctx) {
        const auto n = ctx.gpr[6]; auto *d = rt.memory().raw_pointer(ctx.gpr[4], n); auto *s = rt.memory().raw_pointer(ctx.gpr[5], n);
        if (n != 0u && (!d || !s)) { ctx.set_gpr(2, 0x80000103u); return; }
        if (n != 0u) std::memmove(d, s, n);
        ctx.set_gpr(2, 0u); });
    // Wireless play: the network starts, but like a console with its WLAN switch off it never connects.
    constant("sceUtility", 0x1579a159u, 0u); // sceUtilityLoadNetModule
    constant("sceUtility", 0x64d50c56u, 0u); // sceUtilityUnloadNetModule
    constant("sceNet", 0x39af39a6u, 0u); // sceNetInit
    constant("sceNet", 0x281928a9u, 0u); // sceNetTerm
    constant("sceNetAdhoc", 0xe1d621d7u, 0u); // sceNetAdhocInit
    constant("sceNetAdhoc", 0xa62c6f57u, 0u); // sceNetAdhocTerm
    constant("sceNetAdhocctl", 0xe26f226eu, 0u); // sceNetAdhocctlInit
    constant("sceNetAdhocctl", 0x9d689e13u, 0u); // sceNetAdhocctlTerm
    constant("sceNetAdhocctl", 0x6402490bu, 0u); // sceNetAdhocctlDelHandler
    constant("sceNetAdhocctl", 0x34401d65u, 0u); // sceNetAdhocctlDisconnect
    constant("sceNetAdhoc", 0x157e6225u, 0x80410B03u); // sceNetAdhocPtpClose
    constant("sceNetAdhoc", 0x4da4c788u, 0x80410B03u); // sceNetAdhocPtpSend
    constant("sceNetAdhoc", 0x6f92741bu, 0x80410B03u); // sceNetAdhocPdpCreate
    constant("sceNetAdhoc", 0x7f27bb5eu, 0x80410B03u); // sceNetAdhocPdpDelete
    constant("sceNetAdhoc", 0x877f6d66u, 0x80410B03u); // sceNetAdhocPtpOpen
    constant("sceNetAdhoc", 0x8bea2b3eu, 0x80410B03u); // sceNetAdhocPtpRecv
    constant("sceNetAdhoc", 0x9ac2eeacu, 0x80410B03u); // sceNetAdhocPtpFlush
    constant("sceNetAdhoc", 0x9df81198u, 0x80410B03u); // sceNetAdhocPtpAccept
    constant("sceNetAdhoc", 0xabed3790u, 0x80410B03u); // sceNetAdhocPdpSend
    constant("sceNetAdhoc", 0xdfe53e03u, 0x80410B03u); // sceNetAdhocPdpRecv
    constant("sceNetAdhoc", 0xe08bdac1u, 0x80410B03u); // sceNetAdhocPtpListen
    constant("sceNetAdhoc", 0xfc6fc07bu, 0x80410B03u); // sceNetAdhocPtpConnect
    constant("sceNetAdhocctl", 0x08fff7a0u, 0x80410B03u); // sceNetAdhocctlScan
    constant("sceNetAdhocctl", 0x0ad043edu, 0x80410B03u); // sceNetAdhocctlConnect
    constant("sceNetAdhocctl", 0x5e7f79c9u, 0x80410B03u); // sceNetAdhocctlJoin
    constant("sceNetAdhocctl", 0x81aee1beu, 0x80410B03u); // sceNetAdhocctlGetScanInfo
    constant("sceNetAdhocctl", 0xec0635c1u, 0x80410B03u); // sceNetAdhocctlCreate
    constant("sceNetAdhocctl", 0x20b317a0u, 1u); // sceNetAdhocctlAddHandler
    runtime.register_hle("sceNetAdhocctl", 0x75ecd386u, [](RT &rt, CTX &ctx) {
        if (ctx.gpr[4]) rt.memory().store32(ctx.gpr[4], 0u); ctx.set_gpr(2, 0u); }); // state: disconnected
    runtime.register_hle("sceNet", 0x0bf0a3aeu, [](RT &rt, CTX &ctx) {
        for (std::uint32_t i = 0; i < 6u; ++i) rt.memory().store8(ctx.gpr[4] + i, i == 0u ? 2u : static_cast<std::uint8_t>(i)); ctx.set_gpr(2, 0u); });
    runtime.register_hle("sceNet", 0x89360950u, [](RT &rt, CTX &ctx) {
        char out[18]; const auto b = [&](std::uint32_t i) { return static_cast<unsigned>(rt.memory().load8(ctx.gpr[4] + i)); };
        std::snprintf(out, sizeof out, "%02x:%02x:%02x:%02x:%02x:%02x", b(0), b(1), b(2), b(3), b(4), b(5));
        for (std::uint32_t i = 0; i < sizeof out; ++i) rt.memory().store8(ctx.gpr[5] + i, static_cast<std::uint8_t>(out[i])); ctx.set_gpr(2, 0u); });
    // libc time
    runtime.register_hle("UtilsForUser", 0x71EC4271u, [](RT &rt, CTX &ctx) {
        const std::uint64_t us = 1136073600ull * 1000000ull + virtual_time_us;
        if (ctx.gpr[4]) { rt.memory().store32(ctx.gpr[4], static_cast<std::uint32_t>(us / 1000000u));
                          rt.memory().store32(ctx.gpr[4] + 4u, static_cast<std::uint32_t>(us % 1000000u)); }
        ctx.set_gpr(2, 0u); });
    runtime.register_hle("UtilsForUser", 0x91E4F6A7u, [](RT &, CTX &ctx) { virtual_time_us += 2u; ctx.set_gpr(2, static_cast<std::uint32_t>(virtual_time_us)); });
    runtime.register_hle("UtilsForUser", 0x27CC57F0u, [](RT &rt, CTX &ctx) {
        const auto t = static_cast<std::uint32_t>(1136073600ull + virtual_time_us / 1000000u);
        if (ctx.gpr[4]) rt.memory().store32(ctx.gpr[4], t);
        ctx.set_gpr(2, t); });
    // threads
    runtime.register_hle("ThreadManForUser", 0x912354A7u, [](RT &, CTX &ctx) {
        CTX resume = ctx; resume.pc = ctx.gpr[31]; resume.set_gpr(2, 0u);
        enqueue_continuation(thread_table.current_uid, resume); (void)activate_next_thread(ctx, "rotate"); });
    runtime.register_hle("ThreadManForUser", 0x17C1684Eu, [](RT &rt, CTX &ctx) {
        auto uid = static_cast<std::int32_t>(ctx.gpr[4]); if (uid == 0) uid = thread_table.current_uid;
        const auto it = thread_table.threads.find(uid); const std::uint32_t p = ctx.gpr[5];
        if (it == thread_table.threads.end()) { ctx.set_gpr(2, 0x80020198u); return; }
        const auto &t = it->second; auto &m = rt.memory();
        for (std::uint32_t i = 0; i < 32u; ++i) m.store8(p + 4u + i, i < t.name.size() && i < 31u ? static_cast<std::uint8_t>(t.name[i]) : 0u);
        const std::uint32_t status = t.state == ThreadState::Running ? 1u : t.state == ThreadState::Ready ? 2u
            : t.state == ThreadState::Completed || t.state == ThreadState::Created ? 16u : 4u;
        const std::uint32_t words[]{t.attributes, status, t.entry, t.stack_bottom, t.stack_size, ctx.gpr[28], t.priority, t.priority,
                                    0u, 0u, t.wakeup_count, t.exit_status, 0u, 0u, 0u, 0u, 0u};
        for (std::uint32_t i = 0; i < std::size(words); ++i) m.store32(p + 36u + i * 4u, words[i]);
        ctx.set_gpr(2, 0u); });
    runtime.register_hle("ThreadManForUser", 0xA66B0120u, [](RT &rt, CTX &ctx) {
        const auto it = event_flag_table.flags.find(static_cast<std::int32_t>(ctx.gpr[4])); const std::uint32_t p = ctx.gpr[5];
        if (it == event_flag_table.flags.end()) { ctx.set_gpr(2, 0x8002019Au); return; }
        const auto &f = it->second; auto &m = rt.memory();
        for (std::uint32_t i = 0; i < 32u; ++i) m.store8(p + 4u + i, i < f.name.size() && i < 31u ? static_cast<std::uint8_t>(f.name[i]) : 0u);
        m.store32(p + 36u, f.attributes); m.store32(p + 40u, f.initial_pattern); m.store32(p + 44u, f.current_pattern);
        m.store32(p + 48u, static_cast<std::uint32_t>(f.waiters.size())); ctx.set_gpr(2, 0u); });
    // files
    runtime.register_hle("IoFileMgrForUser", 0x55F4717Du, [](RT &rt, CTX &ctx) {
        sce_cwd = rt.memory().read_c_string(ctx.gpr[4], 1024u); std::cerr << "[io] chdir " << sce_cwd << "\n"; ctx.set_gpr(2, 0u); });
    runtime.register_hle("IoFileMgrForUser", 0x779103A0u, [](RT &rt, CTX &ctx) {
        std::error_code ec; std::filesystem::rename(sce_resolve(rt, rt.memory().read_c_string(ctx.gpr[4], 1024u)),
            sce_resolve(rt, rt.memory().read_c_string(ctx.gpr[5], 1024u)), ec); ctx.set_gpr(2, ec ? 0x80010002u : 0u); });
    runtime.register_hle("IoFileMgrForUser", 0x42EC03ACu, [](RT &rt, CTX &ctx) {
        const auto fd = static_cast<std::int32_t>(ctx.gpr[4]); const std::uint32_t n = ctx.gpr[6];
        const auto *p = reinterpret_cast<const char *>(rt.memory().raw_pointer(ctx.gpr[5], n));
        if (n != 0u && !p) { ctx.set_gpr(2, 0x80000103u); return; }
        if (fd == 1 || fd == 2) { std::cerr << "[game] "; std::cerr.write(p, n); ctx.set_gpr(2, n); return; }
        const auto it = file_table.files.find(fd);
        if (it == file_table.files.end()) { ctx.set_gpr(2, 0x80010009u); return; }
        it->second.write(p, n); it->second.flush(); ctx.set_gpr(2, it->second ? n : 0x80010005u); });
    // Async I/O completes immediately; the result is held until the game collects it.
    const auto forward = [&](std::uint32_t async_nid, std::uint32_t sync_nid, int kind) {
        runtime.register_hle("IoFileMgrForUser", async_nid, [sync_nid, kind](RT &rt, CTX &ctx) {
            CTX call = ctx; rt.invoke_import("IoFileMgrForUser", sync_nid, call);
            std::int64_t result = static_cast<std::int32_t>(call.gpr[2]);
            if (kind == 2) result = static_cast<std::int64_t>(call.gpr[2] | (std::uint64_t{call.gpr[3]} << 32u));
            std::int32_t fd = static_cast<std::int32_t>(ctx.gpr[4]);
            if (kind == 0) fd = result >= 0 ? static_cast<std::int32_t>(result) : file_table.next_fd++;
            sce_async[fd] = SceAsync{result, true, kind == 3};
            ctx.set_gpr(2, kind == 0 ? static_cast<std::uint32_t>(fd) : 0u); }); };
    forward(0x89AA9906u, 0x109F50BCu, 0); forward(0xA0B5A7C2u, 0x6A638D83u, 1);
    forward(0x71B19E77u, 0x27EB27B8u, 2); forward(0xFF5940B6u, 0x810C4BC3u, 3);
    const auto collect = [](RT &rt, CTX &ctx) {
        const auto it = sce_async.find(static_cast<std::int32_t>(ctx.gpr[4]));
        if (it == sce_async.end() || !it->second.pending) { ctx.set_gpr(2, 0x8002032Au); return; }
        if (const auto p = ctx.gpr[5]) { rt.memory().store32(p, static_cast<std::uint32_t>(it->second.result));
            rt.memory().store32(p + 4u, static_cast<std::uint32_t>(static_cast<std::uint64_t>(it->second.result) >> 32u)); }
        it->second.pending = false; if (it->second.close) sce_async.erase(it);
        ctx.set_gpr(2, 0u); };
    runtime.register_hle("IoFileMgrForUser", 0xE23EEC33u, collect); runtime.register_hle("IoFileMgrForUser", 0x3251EA56u, collect);
}
} // namespace vcs
