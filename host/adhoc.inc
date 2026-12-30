// The PSP's wireless "ad hoc" play, carried over UDP. Included in sce_hle.inc.
// The game makes or joins a named group, then sends packets to everyone in it; it uses no streams (Ptp).
// Every copy has a made-up console address and takes the first free port from kFirstPort on. It says hello on all of
// those ports, on this PC and to everyone on its local networks, and to the friend in the settings; packets go straight to the copies heard from.
#include <arpa/inet.h>
#include <deque>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <random>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include "settings.hpp"
namespace vcs::adhoc {
using Clock = std::chrono::steady_clock; using Mac = std::array<std::uint8_t, 6>; using Group = std::array<char, 8>;
constexpr std::uint16_t kFirstPort = 10070, kPorts = 8;
constexpr std::uint32_t kWouldBlock = 0x80410709u, kBadSocket = 0x80410701u, kTooSmall = 0x80410706u, kNoNetwork = 0x80410B03u;
constexpr std::size_t kMaxData = 2048, kSocketRoom = 8192;       // a PDP socket keeps this much, as the game asks for
constexpr Mac kEveryone{255, 255, 255, 255, 255, 255};
enum Event : std::uint32_t { Error = 0, Connected = 1, Disconnected = 2, Scanned = 3 };
enum Kind : std::uint8_t { Hello = 0, Data = 1, Buttons = 2 };   // Buttons: a frame of a match, followed by the mouse's turns
constexpr std::uint16_t kMatchPort = 0x1111;
constexpr char kMagic[4] = {'S', 'C', 'E', '2'};
struct Header { char magic[4]; std::uint8_t kind; Mac from, to; Group group; std::uint8_t ports[4], number[4]; };   // bytes only
static_assert(sizeof(Header) == 33);
constexpr std::size_t kMaxPacket = sizeof(Header) + kMaxData + sizeof(MouseTurns);
struct Packet { Mac from; std::uint16_t port; std::vector<std::uint8_t> data; };
struct Socket { std::uint16_t port; std::deque<Packet> packets; std::size_t bytes; };
struct Peer { sockaddr_in at; Group group; Clock::time_point heard; std::array<std::uint32_t, 64> numbers; std::size_t next; };
struct Seen { Mac from; Clock::time_point at; };

int fd = -1; Mac self{}; Group group{}; bool joined = false, active = false;
std::uint32_t handler = 0, handler_argument = 0; std::map<std::int32_t, Socket> sockets; std::int32_t next_socket = 1;
std::map<Group, Seen> groups; std::deque<std::pair<Clock::time_point, Event>> events; Clock::time_point next_beacon;
std::map<Mac, Peer> peers; Clock::time_point last_buttons;
std::uint64_t sent = 0, received = 0, dropped = 0;

bool diag() { static const bool on = std::getenv("SCE_NET_DIAG") != nullptr; return on; }
std::string name(const Group &g) { return std::string(g.data(), strnlen(g.data(), g.size())); }
// Random, but kept when the program restarts itself for a match: the players know each other by it.
const Mac &address() {
    if (self[0] != 0u) return self;
    if (const char *kept = std::getenv("SCE_NET_ADDRESS"); kept && std::strlen(kept) == 12u) {
        for (std::size_t i = 0; i < 6u; ++i) self[i] = static_cast<std::uint8_t>(std::strtoul(std::string(kept + i * 2u, 2u).c_str(), nullptr, 16));
    } else { std::random_device r; for (auto &b : self) b = static_cast<std::uint8_t>(r()); }
    self[0] = 0x02u;                                                                  // "locally administered"
    char text[13]; for (std::size_t i = 0; i < 6u; ++i) std::snprintf(text + i * 2u, 3u, "%02x", static_cast<unsigned>(self[i]));
    ::setenv("SCE_NET_ADDRESS", text, 1); return self;
}
// The friend from the settings, for play over the internet. Both players enter each other's address: that lets the
// packets through most home routers, and nobody else's are taken in.
std::atomic<in_addr_t> friend_ip{0}; std::uint16_t friend_port = kFirstPort;
void find_friend() {
    std::string name = settings().friend_address; friend_ip = 0; friend_port = kFirstPort; if (name.empty()) return;
    if (const auto colon = name.rfind(':'); colon != std::string::npos) {
        const int port = std::atoi(name.c_str() + colon + 1); if (port > 0 && port < 65536) friend_port = static_cast<std::uint16_t>(port);
        name.resize(colon);
    }
    std::thread([name] {       // looking up a name can take a while
        addrinfo want{}, *list = nullptr; want.ai_family = AF_INET; want.ai_socktype = SOCK_DGRAM;
        const int error = ::getaddrinfo(name.c_str(), nullptr, &want, &list);
        if (error == 0 && list) { friend_ip = reinterpret_cast<const sockaddr_in *>(list->ai_addr)->sin_addr.s_addr; std::cerr << "[net] friend's address found\n"; }
        else std::cerr << "[net] cannot find the friend's address: " << gai_strerror(error) << "\n";
        if (list) ::freeaddrinfo(list);
    }).detach();
}
void open() {
    if (fd >= 0) return;
    const int s = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0); if (s < 0) return;
    const int room = 1 << 20; ::setsockopt(s, SOL_SOCKET, SO_RCVBUF, &room, sizeof room);
    const int yes = 1; ::setsockopt(s, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
    for (std::uint16_t i = 0; i < kPorts; ++i) {
        sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons(static_cast<std::uint16_t>(kFirstPort + i));
        if (::bind(s, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0) { fd = s; find_friend(); std::cerr << "[net] on port " << kFirstPort + i << "\n"; return; }
    }
    ::close(s); std::cerr << "[net] ports " << kFirstPort << " to " << kFirstPort + kPorts - 1 << " are all in use\n";
}
// A frame of a match goes out twice more shortly after, in case the first is lost; otherwise both games wait
// for half a second. The receiver ignores what it already has by its number.
struct Again { Clock::time_point at; sockaddr_in to; std::vector<std::uint8_t> bytes; };
std::deque<Again> again;
// This PC, and the broadcast address of every network it is in.
const std::vector<in_addr_t> &everywhere() {
    static std::vector<in_addr_t> all; static Clock::time_point until;
    if (Clock::now() < until) return all;
    until = Clock::now() + std::chrono::seconds(3); all = {htonl(INADDR_LOOPBACK)}; ifaddrs *list = nullptr;
    if (::getifaddrs(&list) == 0) {
        for (const ifaddrs *i = list; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && (i->ifa_flags & IFF_BROADCAST) && i->ifa_broadaddr) {
                const auto to = reinterpret_cast<const sockaddr_in *>(i->ifa_broadaddr)->sin_addr.s_addr;
                if (to != 0u && std::find(all.begin(), all.end(), to) == all.end()) all.push_back(to);
            }
        ::freeifaddrs(list);
    }
    return all;
}
// Home networks and this PC. From anywhere else only the friend is let in.
bool is_local(in_addr_t address) {
    const std::uint32_t a = ntohl(address);
    return a >> 24 == 127u || a >> 24 == 10u || a >> 20 == 0xAC1u || a >> 16 == 0xC0A8u || a >> 16 == 0xA9FEu;
}
void send(Kind kind, const Mac &to, std::uint16_t from_port, std::uint16_t to_port, const std::uint8_t *bytes, std::size_t size) {
    if (fd < 0) return;
    Header h{}; std::memcpy(h.magic, kMagic, 4); h.kind = kind; h.from = address(); h.to = to; h.group = group;
    h.ports[0] = static_cast<std::uint8_t>(from_port); h.ports[1] = static_cast<std::uint8_t>(from_port >> 8);
    h.ports[2] = static_cast<std::uint8_t>(to_port); h.ports[3] = static_cast<std::uint8_t>(to_port >> 8);
    static std::uint32_t number = std::random_device{}(); ++number; std::memcpy(h.number, &number, 4);
    std::array<std::uint8_t, kMaxPacket> out; std::memcpy(out.data(), &h, sizeof h); if (size) std::memcpy(out.data() + sizeof h, bytes, size);
    std::size_t total = sizeof h + size;
    if (kind == Buttons) { last_buttons = Clock::now(); const MouseTurns turns = match_turns(); std::memcpy(out.data() + total, &turns, sizeof turns); total += sizeof turns; }
    const auto put = [&](const sockaddr_in &a) { (void)::sendto(fd, out.data(), total, 0, reinterpret_cast<const sockaddr *>(&a), sizeof a); };
    if (kind != Hello) {
        bool found = false; const auto now = Clock::now();
        for (const auto &[mac, p] : peers) if (p.group == group && now - p.heard < std::chrono::seconds(10) && (to == kEveryone || to == mac)) {
            put(p.at); found = true;
            if (kind == Buttons) for (const int ms : {12, 25}) again.push_back({now + std::chrono::milliseconds(ms), p.at, {out.begin(), out.begin() + static_cast<std::ptrdiff_t>(total)}});
        }
        if (found) return;
    }
    if (const in_addr_t ip = friend_ip) { sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = ip; a.sin_port = htons(friend_port); put(a); }
    if (kind == Hello && !joined) return;       // looking for a game: only opens the way to the friend
    for (const in_addr_t where : everywhere()) for (std::uint16_t i = 0; i < kPorts; ++i) {
        sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = where; a.sin_port = htons(static_cast<std::uint16_t>(kFirstPort + i)); put(a);
    }
}
// Takes in what has arrived and tells the others about our group.
void poll() {
    if (fd < 0) return;
    std::array<std::uint8_t, kMaxPacket> in;
    for (;;) {
        sockaddr_in at{}; socklen_t at_size = sizeof at;
        auto n = ::recvfrom(fd, in.data(), in.size(), 0, reinterpret_cast<sockaddr *>(&at), &at_size); if (n < 0) break;
        if (static_cast<std::size_t>(n) < sizeof(Header) || (!is_local(at.sin_addr.s_addr) && (friend_ip == 0u || at.sin_addr.s_addr != friend_ip))) continue;
        Header h; std::memcpy(&h, in.data(), sizeof h); if (std::memcmp(h.magic, kMagic, 4) != 0 || h.from == address()) continue;
        std::uint32_t number; std::memcpy(&number, h.number, 4);
        if (!peers.contains(h.from)) {
            if (peers.size() >= 64u) peers.erase(std::min_element(peers.begin(), peers.end(), [](const auto &a, const auto &b) { return a.second.heard < b.second.heard; }));
            char text[INET_ADDRSTRLEN] = ""; ::inet_ntop(AF_INET, &at.sin_addr, text, sizeof text); std::cerr << "[net] heard a copy at " << text << ":" << ntohs(at.sin_port) << "\n";
        }
        Peer &peer = peers[h.from]; peer.at = at; peer.group = h.group; peer.heard = Clock::now();
        if (std::find(peer.numbers.begin(), peer.numbers.end(), number) != peer.numbers.end()) continue;   // came by two ways
        peer.numbers[peer.next++ % peer.numbers.size()] = number;
        groups[h.group] = Seen{h.from, Clock::now()}; if (groups.size() > 64u) groups.erase(groups.begin());
        if (h.kind == Hello || !joined || h.group != group || (h.to != address() && h.to != kEveryone)) continue;
        if (h.kind == Buttons) {
            if (static_cast<std::size_t>(n) < sizeof h + sizeof(MouseTurns)) continue;
            n -= static_cast<decltype(n)>(sizeof(MouseTurns)); MouseTurns turns; std::memcpy(&turns, in.data() + n, sizeof turns); match_received(turns);
        }
        const auto port = static_cast<std::uint16_t>(h.ports[2] | h.ports[3] << 8); const std::size_t size = static_cast<std::size_t>(n) - sizeof h;
        for (auto &[id, s] : sockets) if (s.port == port) {
            if (s.bytes + size > kSocketRoom) { ++dropped; continue; }
            s.packets.push_back({h.from, static_cast<std::uint16_t>(h.ports[0] | h.ports[1] << 8), {in.begin() + sizeof h, in.begin() + n}}); s.bytes += size; ++received;
        }
    }
    const auto now = Clock::now();
    for (std::size_t i = 0; i < again.size();) {
        if (again[i].at > now) { ++i; continue; }
        (void)::sendto(fd, again[i].bytes.data(), again[i].bytes.size(), 0, reinterpret_cast<const sockaddr *>(&again[i].to), sizeof again[i].to);
        again.erase(again.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if ((joined || friend_ip != 0u) && now >= next_beacon) { next_beacon = now + std::chrono::milliseconds(250); if (now - last_buttons > std::chrono::seconds(1)) send(Hello, {}, 0, 0, nullptr, 0); }
}
void later(Event e, int ms) { events.emplace_back(Clock::now() + std::chrono::milliseconds(ms), e); }
void join(const Group &g) {
    open(); group = g; joined = true; next_beacon = {}; std::cerr << "[net] group " << name(g) << "\n"; later(Connected, 100);
}
void leave() {
    if (joined) std::cerr << "[net] left group " << name(group) << ": sent " << sent << ", received " << received << ", dropped " << dropped << "\n";
    joined = false; group = {}; match_over(); again.clear();
}
// After every system call: hand the game's handler what happened, on the thread that is running.
void after_call(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    if (active) {
        // Waiting loops move the game's clock on at once; the port only lets real time catch up at the next picture.
        // The other copy needs real time to answer, so wait here instead.
        if (pace_anchored && virtual_time_us > pace_guest_anchor) {
            const auto target = pace_wall_anchor + std::chrono::microseconds(virtual_time_us - pace_guest_anchor);
            if (target - Clock::now() > std::chrono::microseconds(200)) std::this_thread::sleep_until(target);
        }
        static unsigned skip = 0; if ((++skip & 15u) == 0u) poll();
        if (!events.empty() && Clock::now() >= events.front().first) {
            const Event e = events.front().second; events.pop_front();
            if (diag()) std::cerr << "[net] event " << e << "\n";
            if (handler != 0u) pending_guest_callbacks[thread_table.current_uid].push_back(GuestCallbackInvocation{handler, e, 0u, handler_argument});
        }
    }
    vcs_post_import_hook(rt, ctx);
}

void install(psprecomp::Runtime &runtime) {
    using RT = psprecomp::Runtime; using CTX = psprecomp::AllegrexContext;
    const auto on = [&](const char *lib, std::uint32_t nid, void (*f)(RT &, CTX &)) { runtime.register_hle(lib, nid, f); };
    const auto ok = [](RT &, CTX &ctx) { ctx.set_gpr(2, 0u); };
    const auto get_group = [](RT &rt, std::uint32_t at) { Group g{}; for (std::uint32_t i = 0; i < 8u && at; ++i) { g[i] = static_cast<char>(rt.memory().load8(at + i)); if (!g[i]) break; } return g; };
    static const auto read_group = get_group;
    on("sceUtility", 0x1579a159u, ok); on("sceUtility", 0x64d50c56u, ok);             // load and unload the network modules
    on("sceWlanDrv", 0xD7763699u, [](RT &, CTX &ctx) { ctx.set_gpr(2, 1u); });        // sceWlanGetSwitchState: on
    on("sceNet", 0x39af39a6u, ok); on("sceNet", 0x281928a9u, ok);                     // sceNetInit, Term
    on("sceNetAdhoc", 0xe1d621d7u, ok); on("sceNetAdhoc", 0xa62c6f57u, ok);           // sceNetAdhocInit, Term
    on("sceNet", 0x0bf0a3aeu, [](RT &rt, CTX &ctx) {                                  // sceNetGetLocalEtherAddr
        for (std::uint32_t i = 0; i < 6u; ++i) rt.memory().store8(ctx.gpr[4] + i, address()[i]); ctx.set_gpr(2, 0u); });
    on("sceNet", 0x89360950u, [](RT &rt, CTX &ctx) {                                  // sceNetEtherNtostr
        char out[18]; const auto b = [&](std::uint32_t i) { return static_cast<unsigned>(rt.memory().load8(ctx.gpr[4] + i)); };
        std::snprintf(out, sizeof out, "%02x:%02x:%02x:%02x:%02x:%02x", b(0), b(1), b(2), b(3), b(4), b(5));
        for (std::uint32_t i = 0; i < sizeof out; ++i) rt.memory().store8(ctx.gpr[5] + i, static_cast<std::uint8_t>(out[i])); ctx.set_gpr(2, 0u); });
    // Groups
    on("sceNetAdhocctl", 0xe26f226eu, [](RT &, CTX &ctx) { active = true; ctx.set_gpr(2, 0u); });                                           // Init
    on("sceNetAdhocctl", 0x9d689e13u, [](RT &, CTX &ctx) { leave(); events.clear(); active = false; if (fd >= 0) { ::close(fd); fd = -1; } ctx.set_gpr(2, 0u); });                 // Term
    on("sceNetAdhocctl", 0x20b317a0u, [](RT &, CTX &ctx) { handler = ctx.gpr[4]; handler_argument = ctx.gpr[5]; ctx.set_gpr(2, 0u); });   // AddHandler
    on("sceNetAdhocctl", 0x6402490bu, [](RT &, CTX &ctx) { handler = 0u; ctx.set_gpr(2, 0u); });                                            // DelHandler
    on("sceNetAdhocctl", 0xec0635c1u, [](RT &rt, CTX &ctx) { join(read_group(rt, ctx.gpr[4])); ctx.set_gpr(2, 0u); });                      // Create
    on("sceNetAdhocctl", 0x0ad043edu, [](RT &rt, CTX &ctx) { join(read_group(rt, ctx.gpr[4])); ctx.set_gpr(2, 0u); });                      // Connect
    on("sceNetAdhocctl", 0x5e7f79c9u, [](RT &rt, CTX &ctx) { join(read_group(rt, ctx.gpr[4] + 8u)); ctx.set_gpr(2, 0u); });                 // Join(scan entry)
    on("sceNetAdhocctl", 0x34401d65u, [](RT &, CTX &ctx) { if (joined) later(Disconnected, 50); leave(); ctx.set_gpr(2, 0u); });            // Disconnect
    on("sceNetAdhocctl", 0x75ecd386u, [](RT &rt, CTX &ctx) { if (ctx.gpr[4]) rt.memory().store32(ctx.gpr[4], joined ? 1u : 0u); ctx.set_gpr(2, 0u); });  // GetState
    on("sceNetAdhocctl", 0x08fff7a0u, [](RT &, CTX &ctx) { open(); groups.clear(); later(Scanned, 800); ctx.set_gpr(2, 0u); });             // Scan
    on("sceNetAdhocctl", 0x81aee1beu, [](RT &rt, CTX &ctx) {                          // GetScanInfo(size, entries or 0)
        poll(); auto &m = rt.memory(); const std::uint32_t size = ctx.gpr[4], at = ctx.gpr[5];
        std::vector<std::pair<Group, Mac>> found;
        for (const auto &[g, seen] : groups) if (g[0] != 0 && Clock::now() - seen.at < std::chrono::seconds(2)) found.emplace_back(g, seen.from);
        constexpr std::uint32_t kEntry = 28u; std::uint32_t n = static_cast<std::uint32_t>(found.size());
        if (at != 0u) {
            n = std::min(n, m.load32(size) / kEntry);
            for (std::uint32_t i = 0; i < n; ++i) {
                const std::uint32_t e = at + i * kEntry; m.store32(e, i + 1u < n ? e + kEntry : 0u); m.store32(e + 4u, 1u);
                for (std::uint32_t k = 0; k < 8u; ++k) m.store8(e + 8u + k, static_cast<std::uint8_t>(found[i].first[k]));
                for (std::uint32_t k = 0; k < 8u; ++k) m.store8(e + 16u + k, k < 6u ? found[i].second[k] : 0u);
                m.store32(e + 24u, 0u);
            }
        }
        m.store32(size, n * kEntry); if (diag()) std::cerr << "[net] scan: " << n << " groups\n"; ctx.set_gpr(2, 0u); });
    // Packets
    on("sceNetAdhoc", 0x6f92741bu, [](RT &, CTX &ctx) {                               // PdpCreate(address, port, room, 0)
        const auto id = next_socket++; sockets[id] = Socket{static_cast<std::uint16_t>(ctx.gpr[5]), {}, 0}; ctx.set_gpr(2, static_cast<std::uint32_t>(id)); });
    on("sceNetAdhoc", 0x7f27bb5eu, [](RT &, CTX &ctx) { ctx.set_gpr(2, sockets.erase(static_cast<std::int32_t>(ctx.gpr[4])) ? 0u : kBadSocket); });
    on("sceNetAdhoc", 0xabed3790u, [](RT &rt, CTX &ctx) {                             // PdpSend(id, address, port, data, size, ...)
        const auto it = sockets.find(static_cast<std::int32_t>(ctx.gpr[4])); const std::uint32_t size = ctx.gpr[8];
        const auto *data = rt.memory().raw_pointer(ctx.gpr[7], size);
        if (it == sockets.end()) { ctx.set_gpr(2, kBadSocket); return; }
        if (size > kMaxData || (size != 0u && !data)) { ctx.set_gpr(2, 0x80410711u); return; }
        if (!joined) { ctx.set_gpr(2, kNoNetwork); return; }
        Mac to; for (std::uint32_t i = 0; i < 6u; ++i) to[i] = rt.memory().load8(ctx.gpr[5] + i);
        send(ctx.gpr[6] == kMatchPort ? Buttons : Data, to, it->second.port, static_cast<std::uint16_t>(ctx.gpr[6]), reinterpret_cast<const std::uint8_t *>(data), size); ++sent; ctx.set_gpr(2, 0u); });
    on("sceNetAdhoc", 0xdfe53e03u, [](RT &rt, CTX &ctx) {                             // PdpRecv(id, address, port, data, size, ...); the game never waits in it
        poll(); auto &m = rt.memory(); const auto it = sockets.find(static_cast<std::int32_t>(ctx.gpr[4]));
        if (it == sockets.end()) { ctx.set_gpr(2, kBadSocket); return; }
        auto &s = it->second; if (s.packets.empty()) { ctx.set_gpr(2, kWouldBlock); return; }
        const Packet &p = s.packets.front(); const auto size = static_cast<std::uint32_t>(p.data.size()), room = m.load32(ctx.gpr[8]);
        m.store32(ctx.gpr[8], size); if (size > room) { ctx.set_gpr(2, kTooSmall); return; }
        for (std::uint32_t i = 0; i < 6u; ++i) m.store8(ctx.gpr[5] + i, p.from[i]);
        if (ctx.gpr[6]) m.store16(ctx.gpr[6], p.port);
        if (size) std::memcpy(m.raw_pointer(ctx.gpr[7], size), p.data.data(), size);
        s.bytes -= size; s.packets.pop_front(); ctx.set_gpr(2, 0u); });
    for (const std::uint32_t ptp : {0x157e6225u, 0x4da4c788u, 0x877f6d66u, 0x8bea2b3eu, 0x9ac2eeacu, 0x9df81198u, 0xe08bdac1u, 0xfc6fc07bu})
        on("sceNetAdhoc", ptp, [](RT &, CTX &ctx) { ctx.set_gpr(2, kNoNetwork); });
    psprecomp::set_runtime_post_import_hook(&after_call);
}
} // namespace vcs::adhoc
namespace vcs { bool sce_net_joined() { return adhoc::joined; } }
