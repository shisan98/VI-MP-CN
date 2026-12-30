// wire_test: the client's C++ protocol (wire.h) against a real vimp-server, with no game.
//
//   vimp-server --bind 127.0.0.1:7799        (and, optionally, vimp-bot --server 127.0.0.1:7799 ...)
//   wire_test [127.0.0.1:7799] [loss 0.3]
//   wire_test --tuning-test [127.0.0.1:7799] [loss 0]  (two peers, requires the tuning handshake)
//
// Two clients, A and B, in this process, each on its own socket, and datagrams dropped at random
// both ways (`loss`). A says its model, walks and jumps 10 times; B must learn A's name and model,
// get A's poses on the shared clock and all 10 jumps, once each and in order. Then A leaves and B
// must be told. Exit code 0 when everything held.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include "posix_net.h"
#endif

#include <cstdio>
#include <random>
#include <set>

#include "wire.h"
#include "anim.h"
#include "latent.h"
#include "vehstate.h"
#include "outfit.h"

using namespace wire;

namespace {

std::mt19937 g_rng(12345);
double g_loss = 0.3;
bool g_phase0 = false;
bool lose() { return std::uniform_real_distribution<double>(0, 1)(g_rng) < g_loss; }
uint64_t nowMs() { return GetTickCount64(); }

struct Remote {
    std::string name;
    uint8_t kind = 0;
    uint16_t owner = 0;
    uint16_t vehNet = 0;
    int8_t seat = 0;
    uint64_t model = 0;
    std::deque<std::pair<uint32_t, Pose>> samples;
    std::vector<std::pair<uint32_t, uint8_t>> events;  // the jumps: when, and their number
    std::vector<anim::Melee> melee;                    // EVENT_MELEE (animation sync)
    anim::MotionNode motion;
    bool haveMotion = false;
};

struct Client {
    const char* label = "";
    SOCKET s = INVALID_SOCKET;
    sockaddr_in server{};
    int id = -1;
    RelSend tx;
    RelRecv rx;
    ClockSync clock;
    std::map<uint16_t, Remote> remotes;
    std::set<uint16_t> gone;
    uint32_t seq = 0;
    uint16_t car = 0;  // the network id of our claimed car (A)
    // Vehicles the server hands over (blob kinds 10 HELLO_VEHICLES, 11 OWNER, 13 SEAT): only with a server that
    // answers; an older one ignores our HELLO_VEHICLES and the rest of the test runs as before.
    bool vehicles = false, plates = false;
    bool tuningReady = false, badTuning = false;
    std::vector<uint8_t> tuningPart;
    std::vector<std::vector<uint8_t>> tuningIn;
    // C12 (blob kinds 68 HELLO_VEH_HITS, 69 VEH_HIT): the server answered, and the hits it passed us.
    bool vehHits = false;
    std::vector<std::vector<uint8_t>> vehHitsIn;
    std::map<uint16_t, std::pair<uint16_t, std::string>> plate;
    int badTails = 0;  // snapshots whose spin tail did not read
    std::map<uint16_t, std::pair<uint16_t, uint16_t>> owners;  // net -> (owner, epoch)
    std::map<std::pair<uint16_t, int>, uint16_t> seats;         // (net, seat) -> player
    std::vector<std::pair<int, int>> refused;                    // (seat, result)
    std::map<uint16_t, std::pair<uint16_t, vehstate::State>> veh;  // VEHSTATE: net -> (version, state)
    std::map<uint16_t, outfit::Assembler> outfitParts;              // OUTFIT: player -> its parts as they arrive
    std::map<uint16_t, outfit::List> outfits;                       // and its last whole list
    uint16_t outfitVersion = 0;
    // PvP (blob kinds 16 HELLO_COMBAT, 17 HIT, 18 HURT; docs/PROTOCOL.md): the server's rule, and the hurts we got.
    bool combat = false;
    uint8_t pvpRule = 0xFF;
    // Phase 0 (N1/N2/N3/N4/N12): negotiated via KIND_HELLO_NET (41) when --phase0 is passed.
    uint8_t netCaps = 0;
    uint32_t sessionToken = 0;
    QuantDecoder qdec;
    uint32_t quantSnaps = 0, batchRx = 0, tokenRx = 0;
    uint64_t session = 0;
    struct Hurt { uint16_t from, damage; uint64_t weapon; };
    std::vector<Hurt> hurts;
    void hit(uint16_t target, uint16_t damage, uint64_t weapon) {
        std::vector<uint8_t> b(12);
        std::memcpy(b.data(), &target, 2);
        std::memcpy(b.data() + 2, &damage, 2);
        std::memcpy(b.data() + 4, &weapon, 8);
        blob(17, b);
    }

    // Our OUTFIT (as client/outfitsync.h sends it): every part, each a newer version of its node.
    void sendOutfit(const outfit::List& l) {
        auto parts = outfit::pack(l);
        for (size_t i = 0; i < parts.size(); ++i) {
            Item it;
            it.kind = ITEM_NODE;
            it.net = static_cast<uint16_t>(id);
            it.node = static_cast<uint8_t>(outfit::NODE_OUTFIT + i);
            it.version = ++outfitVersion;
            it.data = parts[i];
            tx.push(it);
        }
    }

    // VEHSTATE of vehicle `net`, newer than the last one seen of it (as client/vehsync.h sends it).
    void sendState(uint16_t net, const vehstate::State& st) {
        auto& k = veh[net];
        k.second = st;
        Item it;
        it.kind = ITEM_NODE;
        it.net = net;
        it.node = vehstate::NODE_VEHSTATE;
        it.version = ++k.first;
        it.data = vehstate::data(st);
        tx.push(it);
    }

    void sendPlate(uint16_t net, uint16_t version, const std::string& text) {
        Item it;
        it.kind = ITEM_NODE;
        it.net = net;
        it.node = NODE_PLATE;
        it.version = version;
        it.data.push_back(0);
        it.data.insert(it.data.end(), text.begin(), text.end());
        tx.push(it);
    }

    void blob(uint8_t kind, const std::vector<uint8_t>& b) {
        // Same fragment size and empty hello as vimp.cpp's sendBlob.
        size_t off = 0;
        do {
            const size_t end = std::min(off + kMaxData, b.size());
            Item it;
            it.kind = ITEM_BLOB;
            it.blobKind = kind;
            it.more = end != b.size();
            it.data.assign(b.begin() + off, b.begin() + end);
            tx.push(it);
            off = end;
        } while (off < b.size());
    }
    uint16_t epochOf(uint16_t net) const {
        auto f = owners.find(net);
        return f == owners.end() ? 0 : f->second.second;
    }

    void send(const Writer& w) {
        if (lose()) return;
        if (sessionToken != 0 && w.b.size() >= 3 && w.b[2] != HELLO) {
            auto wrapped = wrapToken(sessionToken, w.b);
            sendto(s, reinterpret_cast<const char*>(wrapped.data()), static_cast<int>(wrapped.size()), 0,
                   reinterpret_cast<const sockaddr*>(&server), sizeof server);
            return;
        }
        sendto(s, reinterpret_cast<const char*>(w.b.data()), static_cast<int>(w.b.size()), 0,
               reinterpret_cast<const sockaddr*>(&server), sizeof server);
    }

    void sendRaw(const Writer& w) {
        if (sessionToken != 0 && w.b.size() >= 3 && w.b[2] != HELLO) {
            auto wrapped = wrapToken(sessionToken, w.b);
            sendto(s, reinterpret_cast<const char*>(wrapped.data()), static_cast<int>(wrapped.size()), 0,
                   reinterpret_cast<const sockaddr*>(&server), sizeof server);
            return;
        }
        sendto(s, reinterpret_cast<const char*>(w.b.data()), static_cast<int>(w.b.size()), 0,
               reinterpret_cast<const sockaddr*>(&server), sizeof server);
    }

    void onItem(const Item& it) {
        switch (it.kind) {
        case ITEM_ENTITY:
            if (it.owner == id && it.local == 1) car = it.net;
            else if (it.net != id) {
                remotes[it.net].kind = it.entityKind;
                remotes[it.net].owner = it.owner;
            }
            break;
        case ITEM_GONE:
            remotes.erase(it.net);
            gone.insert(it.net);
            break;
        case ITEM_NODE: {
            if (it.node == NODE_PLATE && plates && it.data.size() >= 2 && it.data.front() == 0)
                plate[it.net] = {it.version, std::string(it.data.begin() + 1, it.data.end())};
            vehstate::State st;
            if (it.node == vehstate::NODE_VEHSTATE && vehstate::read(it.data, st)) veh[it.net] = {it.version, st};
            outfit::List whole;
            if (outfit::isNode(it.node) && outfitParts[it.net].feed(it.node, it.data, whole)) outfits[it.net] = whole;
            auto f = remotes.find(it.net);
            if (f == remotes.end()) break;
            if (it.node == NODE_IDENTITY) f->second.name.assign(it.data.begin(), it.data.end());
            if (it.node == NODE_APPEARANCE && it.data.size() >= 8) std::memcpy(&f->second.model, it.data.data(), 8);
            if (it.node == anim::NODE_MOTION) f->second.haveMotion = anim::readMotion(it.data, f->second.motion);
            if (it.node == NODE_VEHICLE && it.data.size() >= 3) {
                std::memcpy(&f->second.vehNet, it.data.data(), 2);
                f->second.seat = static_cast<int8_t>(it.data[2]);
            }
            break;
        }
        case ITEM_EVENT: {
            auto f = remotes.find(it.net);
            anim::Melee m;
            if (f != remotes.end() && it.event == anim::EVENT_MELEE && anim::readMelee(it.data, m)) f->second.melee.push_back(m);
            else if (f != remotes.end() && it.event == EVENT_JUMP)
                f->second.events.push_back({it.t, static_cast<uint8_t>(it.data.empty() ? 0 : it.data[0])});
            break;
        }
        case ITEM_BLOB: {
            const auto& d = it.data;
            auto u16 = [&](size_t at) { return static_cast<uint16_t>(d[at] | d[at + 1] << 8); };
            if (it.blobKind == KIND_HELLO_TUNING && d.empty() && !it.more) tuningReady = true;
            if (it.blobKind == KIND_TUNING) {
                if (!tuningReady || tuningPart.size() + d.size() > kMaxTuning) {
                    badTuning = true;
                    break;
                }
                tuningPart.insert(tuningPart.end(), d.begin(), d.end());
                if (it.more) break;
                uint16_t net, epoch;
                uint32_t revision;
                tuning::Equipment kit;
                if (!readVehicleTuning(tuningPart, net, epoch, revision, kit) ||
                    vehicleTuning(net, epoch, revision, kit) != tuningPart) badTuning = true;
                tuningIn.emplace_back();
                tuningPart.swap(tuningIn.back());
                break;
            }
            if (it.blobKind == 10) vehicles = true;
            if (it.blobKind == KIND_HELLO_VEH_HITS && d.empty()) vehHits = true;
            if (it.blobKind == KIND_VEH_HIT) vehHitsIn.push_back(d);
            if (it.blobKind == KIND_HELLO_PLATES && d.empty()) plates = true;
            if (it.blobKind == 16) {
                combat = true;
                pvpRule = d.empty() ? 0xFF : d[0];
            }
            if (it.blobKind == 18 && d.size() >= 12) {
                Hurt h{u16(0), u16(2), 0};
                std::memcpy(&h.weapon, d.data() + 4, 8);
                hurts.push_back(h);
            }
            if (it.blobKind == 11 && d.size() >= 7) {
                owners[u16(0)] = {u16(2), u16(4)};
                if (u16(2) == id) remotes.erase(u16(0));  // ours to drive now: no longer someone else's
            }
            if (it.blobKind == 13 && d.size() >= 6) {
                if (d[5]) refused.push_back({static_cast<int8_t>(d[2]), d[5]});
                else if (u16(3)) seats[{u16(0), static_cast<int8_t>(d[2])}] = u16(3);
                else seats.erase({u16(0), static_cast<int8_t>(d[2])});
            }
            if (it.blobKind == 41 && !d.empty()) {
                netCaps = d[0];
                if ((netCaps & NET_TOKEN) && d.size() >= 5) std::memcpy(&sessionToken, d.data() + 1, 4);
            }
            break;
        }
        }
    }

    void receive(uint64_t now) {
        uint8_t buf[1500];
        for (;;) {
            int n = recv(s, reinterpret_cast<char*>(buf), sizeof buf, 0);
            if (n <= 0) break;
            if (lose() || n < 3) continue;
            const uint8_t* ptr = buf;
            size_t len = static_cast<size_t>(n);
            std::vector<uint8_t> unwrapped;
            if (ptr[2] == TOKEN_WRAP) {
                uint32_t tok = 0;
                if (!unwrapToken(ptr, len, tok, unwrapped)) continue;
                if (sessionToken != 0 && tok != sessionToken) continue;
                ++tokenRx;
                ptr = unwrapped.data();
                len = unwrapped.size();
                if (len < 3) continue;
            }
            Reader r{ptr + 3, len - 3};
            switch (ptr[2]) {
            case WELCOME: {
                uint16_t got = r.get<uint16_t>();
                r.get<uint16_t>();
                uint64_t sm = r.get<uint64_t>();
                if (r.ok && id < 0) {
                    id = got;
                    if (!clock.have) {
                        clock.offset = static_cast<int64_t>(sm) - static_cast<int64_t>(now);
                        clock.have = true;
                    }
                    printf("%s: welcome, id %d\n", label, id);
                }
                break;
            }
            case REFUSE:
                printf("%s: refused: %s\n", label, r.str().c_str());
                exit(2);
            case PONG: {
                uint64_t t = r.get<uint64_t>(), sm = r.get<uint64_t>();
                if (r.ok) clock.onPong(t, sm, now);
                break;
            }
            case SNAPSHOT: {
                r.get<uint32_t>();
                uint8_t count = r.get<uint8_t>();
                // Entries, then the spin tail (as vimp.cpp reads it).
                std::vector<std::pair<uint16_t, std::pair<uint32_t, Pose>>> got;
                for (int i = 0; i < count && r.ok; ++i) {
                    uint16_t net = r.get<uint16_t>();
                    uint32_t t = r.get<uint32_t>();
                    Pose p = r.pose();
                    if (r.ok) got.push_back({net, {t, p}});
                }
                if (r.ok && r.n >= 2 && r.p[0] == SNAP_SPIN) {
                    r.get<uint8_t>();
                    uint8_t spins = r.get<uint8_t>();
                    for (int i = 0; i < spins && r.ok; ++i) {
                        uint8_t at = r.get<uint8_t>();
                        float sp[3];
                        r.spin(sp);
                        if (r.ok && at < got.size()) {
                            got[at].second.second.hasSpin = true;
                            memcpy(got[at].second.second.spin, sp, sizeof sp);
                        }
                    }
                    if (!r.ok) ++badTails;
                }
                if (r.ok && r.n >= 9 && r.p[0] == SNAP_ACK) {
                    r.get<uint8_t>();
                    uint32_t au = r.get<uint32_t>(), am = r.get<uint32_t>();
                    if (r.ok) tx.onAck(au, am, now);
                }
                for (auto& [net, tp] : got) {
                    auto f = remotes.find(net);
                    if (f != remotes.end()) {
                        f->second.samples.push_back(tp);
                        if (f->second.samples.size() > 64) f->second.samples.pop_front();
                    }
                }
                break;
            }
            case SNAPSHOT_QUANT: {
                uint32_t tick = 0, au = 0, am = 0;
                bool hasAck = false;
                std::vector<QuantEntry> entries;
                if (qdec.decode(ptr, len, tick, hasAck, au, am, entries)) {
                    ++quantSnaps;
                    if (hasAck) tx.onAck(au, am, now);
                    if (netCaps & NET_DELTA) rx.ackDue = true;
                    for (const auto& e : entries) {
                        auto f = remotes.find(e.net);
                        if (f != remotes.end()) {
                            f->second.samples.push_back({e.t, e.pose});
                            if (f->second.samples.size() > 64) f->second.samples.pop_front();
                        }
                    }
                }
                break;
            }
            case REL: {
                uint32_t sq = r.get<uint32_t>();
                Item it = r.item();
                if (r.ok)
                    for (const Item& got : rx.onRel(sq, std::move(it))) onItem(got);
                break;
            }
            case REL_BATCH: {
                uint32_t au = r.get<uint32_t>(), am = r.get<uint32_t>();
                uint8_t count = r.get<uint8_t>();
                if (r.ok) {
                    ++batchRx;
                    tx.onAck(au, am, now);
                    for (uint8_t i = 0; i < count && r.ok; ++i) {
                        uint32_t sq = r.get<uint32_t>();
                        Item it = r.item();
                        if (r.ok)
                            for (const Item& got : rx.onRel(sq, std::move(it))) onItem(got);
                    }
                }
                break;
            }
            case ACK: {
                uint32_t upto = r.get<uint32_t>(), mask = r.get<uint32_t>();
                if (r.ok) tx.onAck(upto, mask, now);
                break;
            }
            }
        }
    }

    void tick(uint64_t now) {
        static uint64_t lastHello[3] = {0, 0, 0}, lastPing[3] = {0, 0, 0};
        int k = label[0] - 'A';
        if (id < 0 && now - lastHello[k] >= 300) {
            if (!session) session = (static_cast<uint64_t>(now) << 8) ^ static_cast<uint64_t>(k + 1);
            Writer w(HELLO);
            w.put<uint16_t>(kVersion);
            w.str(std::string("cpp") + label);
            w.put<uint8_t>(0);  // install key (empty)
            w.put<uint8_t>(0);  // password (empty)
            w.put<uint64_t>(session);
            // Our version, as vimp.dll sends it: a server with vimp_min_client_version (its own version by
            // default) turns one that says none or an older one away.
            const char* ver = VIMP_VERSION_STR;
            w.put<uint8_t>(static_cast<uint8_t>(std::strlen(ver)));
            for (const char* p = ver; *p; ++p) w.put<uint8_t>(static_cast<uint8_t>(*p));
            send(w);
            lastHello[k] = now;
        }
        if (now - lastPing[k] >= 250) {
            Writer w(PING);
            w.put<uint64_t>(now);
            send(w);
            lastPing[k] = now;
        }
        bool piggybacked = false;
        if (id >= 0) {
            if (netCaps & NET_BATCH) {
                uint32_t au = 0, am = 0;
                rx.ackPair(au, am);
                if (tx.dueBatches(now, 32, 1200, au, am, [this](const Writer& w) { send(w); }) > 0) piggybacked = true;
            } else {
                tx.due(now, 32, [this](const Writer& w) { send(w); });
            }
        }
        if (rx.ackDue && (!piggybacked || ((netCaps & NET_DELTA) && qdec.hasSnapTick))) {
            send((netCaps & NET_DELTA) && qdec.hasSnapTick ? rx.ackWithSnap(qdec.lastSnapTick) : rx.ack());
            rx.ackDue = false;
        }
    }

    void move(const Pose& p, uint64_t now, int net = -1) {
        if (id < 0) return;
        Writer w(MOVE);
        w.put<uint16_t>(static_cast<uint16_t>(net >= 0 ? net : id));
        w.put<uint32_t>(++seq);
        w.put<uint32_t>(clock.serverNow(now));
        w.pose(p);
        if (net >= 0 && vehicles) {
            w.put<uint16_t>(epochOf(static_cast<uint16_t>(net)));
            if (p.hasSpin) w.spin(p.spin);
        }
        send(w);
    }
};

bool open(Client& c, const char* host, const char* port) {
    c.s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(c.s, FIONBIO, &nb);
    BOOL off = FALSE;
    DWORD ret = 0;
    WSAIoctl(c.s, _WSAIOW(IOC_VENDOR, 12), &off, sizeof off, nullptr, 0, &ret, nullptr, nullptr);
#else
    if (c.s == INVALID_SOCKET || fcntl(c.s, F_SETFL, O_NONBLOCK) != 0) return false;
#endif
    c.server.sin_family = AF_INET;
    c.server.sin_port = htons(static_cast<uint16_t>(atoi(port)));
    return inet_pton(AF_INET, host, &c.server.sin_addr) == 1;
}

int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}

// A vehicle's spin on the wire, byte for byte as proto/src/lib.rs writes it (its test checks the same bytes).
void spinChecks() {
    Pose p;
    p.hasSpin = true;
    p.spin[0] = 0.25f;
    p.spin[1] = -1.5f;
    p.spin[2] = 2.125f;
    Writer w(MOVE);
    w.put<uint16_t>(4);
    w.put<uint32_t>(9);
    w.put<uint32_t>(77);
    w.pose(p);
    w.put<uint16_t>(513);
    w.spin(p.spin);
    const uint8_t tail[] = {0x01, 0x02, 0xFA, 0x00, 0x24, 0xFA, 0x4D, 0x08};
    check(w.b.size() == 50 + 8 && memcmp(w.b.data() + 50, tail, sizeof tail) == 0, "spin: after the epoch, i16 thousandths of a rad/s");
    Reader r{w.b.data() + 52, 6};
    float back[3];
    r.spin(back);
    check(r.ok && back[0] == 0.25f && back[1] == -1.5f && back[2] == 2.125f, "spin: read back");
    float wild[3] = {40.0f, -40.0f, NAN};
    Writer x(MOVE);
    x.spin(wild);
    Reader rx{x.b.data() + 3, 6};
    rx.spin(back);
    check(back[0] == kSpinMax && back[1] == -kSpinMax && back[2] == 0.0f, "spin: held within an i16, not a number sent as 0");
}

void phase0AndPolishChecks() {
    // N12: session token wrap & unwrap round-trip.
    Writer ping(PING);
    ping.put<uint64_t>(123456ull);
    auto wrapped = wrapToken(0xCAFEBABEu, ping.b);
    uint32_t tok = 0;
    std::vector<uint8_t> inner;
    check(wrapped.size() == ping.b.size() + 5 && unwrapToken(wrapped.data(), wrapped.size(), tok, inner) &&
              tok == 0xCAFEBABEu && inner == ping.b,
          "N12: session token wrap/unwrap round-trip");

    // N1: RelSend::dueBatches packs multiple items with piggybacked ACK into <= 1200 bytes.
    RelSend tx;
    for (uint16_t i = 1; i <= 10; ++i) {
        Item it;
        it.kind = ITEM_NODE;
        it.net = i;
        it.node = 9;
        it.version = 1;
        it.data.assign(180, 0x5A);
        tx.push(it);
    }
    size_t batches = 0, unpacked = 0;
    bool allFit = true, ackOk = true;
    tx.dueBatches(100, 32, 1200, 7, 0b101, [&](const Writer& w) {
        ++batches;
        if (w.b.size() > 1200 || w.b.size() < 12 || w.b[2] != REL_BATCH) allFit = false;
        Reader r{w.b.data() + 3, w.b.size() - 3};
        uint32_t u = r.get<uint32_t>(), m = r.get<uint32_t>();
        uint8_t c = r.get<uint8_t>();
        if (u != 7 || m != 0b101) ackOk = false;
        for (uint8_t i = 0; i < c && r.ok; ++i) {
            r.get<uint32_t>();
            r.item();
            ++unpacked;
        }
        if (!r.ok) allFit = false;
    });
    check(batches >= 2 && batches <= 4 && unpacked == 10 && allFit && ackOk, "N1: REL_BATCH packing + piggybacked ACK");

    // N2: Jacobson/Karels RTO + fast retransmit on ACK gap.
    RelSend rtoTx;
    rtoTx.rtoMode = true;
    rtoTx.fastRetransmit = true;
    Item g1, g2;
    g1.kind = ITEM_GONE; g1.net = 1;
    g2.kind = ITEM_GONE; g2.net = 2;
    rtoTx.push(g1);
    rtoTx.push(g2);
    size_t sent0 = 0;
    rtoTx.due(100, 16, [&](const Writer&) { ++sent0; });
    rtoTx.onAck(0, 1, 140);  // seq 2 acked, seq 1 missing
    size_t fastCount = 0;
    rtoTx.due(140, 16, [&](const Writer&) { ++fastCount; });
    check(sent0 == 2 && fastCount == 1 && rtoTx.fastResents == 1, "N2: fast retransmit on ACK mask gap");

    // N3/N4: QuantDecoder decodes full quantized snapshot and delta snapshot against base_tick.
    QuantDecoder qdec;
    Writer q1(SNAPSHOT_QUANT);
    q1.put<uint32_t>(10u);           // tick
    q1.put<uint8_t>(1);              // count
    q1.put<uint8_t>(1);              // flags: bit 0 = ack
    q1.put<uint32_t>(3u);            // ack_upto
    q1.put<uint32_t>(0b10u);         // ack_mask
    q1.put<uint16_t>(7);             // net
    q1.put<uint32_t>(1000u);         // t
    q1.put<uint8_t>(Q_POS | Q_HEADING | Q_VEL | Q_FLAGS);
    auto putI24 = [&](int32_t v) {
        q1.b.push_back(static_cast<uint8_t>(v & 0xFF));
        q1.b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        q1.b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    };
    putI24(12345); putI24(-54321); putI24(2500);  // pos (12.345, -54.321, 2.500)
    q1.put<uint16_t>(16384);         // heading 90.0 deg
    q1.put<int16_t>(500); q1.put<int16_t>(-250); q1.put<int16_t>(0);  // vel (5.0, -2.5, 0)
    q1.put<uint8_t>(5);              // flags
    uint32_t tickOut = 0, au = 0, am = 0;
    bool hasAck = false;
    std::vector<QuantEntry> entries;
    bool ok1 = qdec.decode(q1.b.data(), q1.b.size(), tickOut, hasAck, au, am, entries);
    check(ok1 && tickOut == 10 && hasAck && au == 3 && am == 2 && entries.size() == 1 &&
              std::fabs(entries[0].pose.pos[0] - 12.345f) < 0.002f && std::fabs(entries[0].pose.heading - 90.0f) < 0.02f,
          "N3: SNAPSHOT_QUANT full quantized decode");

    // Same two-entry fixture as the Rust encoder test.
    const uint8_t packed[] = {'V', 'M', SNAPSHOT_PACKED, 8, 0, 0, 0, 2, 0,
                              0x45, 0, 0, 0, 7, 42, 29, 1, 0, 0, 0, 8};
    QuantDecoder packedDec;
    check(packedDec.decode(packed, sizeof(packed), tickOut, hasAck, au, am, entries) &&
              tickOut == 8 && !hasAck && entries.size() == 2 && entries[0].net == 7 &&
              entries[1].net == 8 && entries[1].t == 42, "packed snapshot");
    for (size_t n = 0; n < sizeof(packed); ++n)
        check(!packedDec.decode(packed, n, tickOut, hasAck, au, am, entries), "truncated packed snapshot");

    Writer q2(SNAPSHOT_QUANT);
    q2.put<uint32_t>(11u);
    q2.put<uint8_t>(1);
    q2.put<uint8_t>(2);              // flags: bit 1 = base_tick
    q2.put<uint32_t>(10u);           // base_tick
    q2.put<uint16_t>(7);
    q2.put<uint32_t>(1050u);
    q2.put<uint8_t>(Q_POS_DELTA);
    q2.put<int16_t>(1500); q2.put<int16_t>(0); q2.put<int16_t>(0);  // +1.5 m on x
    bool ok2 = qdec.decode(q2.b.data(), q2.b.size(), tickOut, hasAck, au, am, entries);
    check(ok2 && tickOut == 11 && entries.size() == 1 &&
              std::fabs(entries[0].pose.pos[0] - 13.845f) < 0.003f && std::fabs(entries[0].pose.vel[0] - 5.0f) < 0.02f,
          "N4: SNAPSHOT_QUANT delta decode against base_tick");

    // Multi-chunk same-tick SNAPSHOT_QUANT merges both chunks into history[11] without losing chunk 1.
    Writer q2b(SNAPSHOT_QUANT);
    q2b.put<uint32_t>(11u);
    q2b.put<uint8_t>(1);
    q2b.put<uint8_t>(0);
    q2b.put<uint16_t>(8);
    q2b.put<uint32_t>(1050u);
    q2b.put<uint8_t>(Q_POS | Q_HEADING | Q_VEL | Q_FLAGS);
    auto putI24b = [&](int32_t v) {
        q2b.b.push_back(static_cast<uint8_t>(v & 0xFF));
        q2b.b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        q2b.b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    };
    putI24b(2000); putI24b(3000); putI24b(4000);
    q2b.put<uint16_t>(0);
    q2b.put<int16_t>(0); q2b.put<int16_t>(0); q2b.put<int16_t>(0);
    q2b.put<uint8_t>(0);
    bool ok2b = qdec.decode(q2b.b.data(), q2b.b.size(), tickOut, hasAck, au, am, entries);
    Pose p7, p8;
    check(ok2b && qdec.lookup(11u, 7, p7) && qdec.lookup(11u, 8, p8) &&
              std::fabs(p7.pos[0] - 13.845f) < 0.003f && std::fabs(p8.pos[0] - 2.0f) < 0.003f,
          "N4: multi-chunk same-tick SNAPSHOT_QUANT preserves both chunks in history");

    // D2: a door counts as open from a third of the way, and as shut again only when nearly closed.
    check(!vehstate::doorOpen(0.29f, false) && vehstate::doorOpen(0.3f, false) && vehstate::doorOpen(0.11f, true) &&
              !vehstate::doorOpen(0.1f, true),
          "D2: a door's two thresholds");
    {
        const uint8_t trunk = 1 << 5;
        vehstate::DoorWatch d;
        check(!d.look(0, 0, 0) && !d.look(trunk, 0, 0) && d.look(trunk, 0, 0) == trunk && !d.look(trunk, 0, 0),
              "D2: a trunk we open on a copy is told on the second look, once");
        check(!d.look(trunk, trunk, 0) && !d.look(0, trunk, 0) && d.look(0, trunk, 0) == trunk, "D2: and shut again");
        vehstate::DoorWatch late;
        check(!late.look(0, trunk, 0) && !late.look(0, trunk, 0) && !late.look(0, trunk, 0),
              "D2: a door its owner opened that did not move here yet is not ours");
        vehstate::DoorWatch off;
        check(!off.look(0, 0, 0) && !off.look(1, 0, 1) && !off.look(1, 0, 1), "D2: a door broken off is not told");
    }
    // S6/S7/S8: vehstate flags2 + radioStation round-trip and backwards compatibility.
    vehstate::State vs, vsBack;
    vs.flags2 = vehstate::kHorn | vehstate::kEngineOn | vehstate::kDoorsLocked | vehstate::kRadioKnown;
    vs.radioStation = 42u;
    auto vb = vehstate::data(vs);
    check(vb.size() == vehstate::kSize + 5 && vehstate::read(vb, vsBack) && vsBack == vs &&
              (vsBack.flags2 & vehstate::kRadioKnown) && vsBack.radioStation == 42u,
          "S6-S8: vehstate flags2 + radioStation round-trip");

    // D15/D17: dirt and the roof after the radio, or straight after flags2; an older reader stops before them.
    vehstate::State body, bodyBack;
    body.flags2 = vehstate::kHorn | vehstate::kRadioKnown | vehstate::kBodyKnown;
    body.radioStation = 7u;
    body.dirt = 9;
    body.flags3 = vehstate::kRoofDown;
    auto bb = vehstate::data(body);
    check(bb.size() == vehstate::kSize + 7 && bb[vehstate::kSize + 5] == 9 && bb[vehstate::kSize + 6] == vehstate::kRoofDown &&
              vehstate::read(bb, bodyBack) && bodyBack == body,
          "D15/D17: dirt and roof after the radio, both ways");
    vehstate::State noRadio, noRadioBack;
    noRadio.flags2 = vehstate::kBodyKnown;
    noRadio.dirt = 15;
    auto nb = vehstate::data(noRadio);
    check(nb.size() == vehstate::kSize + 3 && vehstate::read(nb, noRadioBack) && noRadioBack == noRadio,
          "D15/D17: dirt and roof without a radio");
    std::vector<uint8_t> cut(bb.begin(), bb.end() - 2);
    vehstate::State cutBack;
    check(vehstate::read(cut, cutBack) && !(cutBack.flags2 & vehstate::kBodyKnown) && cutBack.radioStation == 7u && cutBack.dirt == 0,
          "D15/D17: a node cut before them reads as not said");
    // D8: the engine.
    {
        vehstate::State e;
        check(vehstate::engineAtStart(false, e) && vehstate::engineAtStart(true, e), "D8: a copy whose owner says nothing starts running");
        e.flags2 = vehstate::kBodyKnown;
        check(vehstate::engineAtStart(true, e), "D8: an older game's parked car says nothing of its engine");
        e.flags3 = vehstate::kEngineKnown;
        check(!vehstate::engineAtStart(true, e), "D8: a parked car's copy is made with its engine off");
        vehstate::State eBack;
        check(vehstate::read(vehstate::data(e), eBack) && eBack == e, "D8: the engine bit both ways");
        e.flags2 |= vehstate::kEngineOn;
        check(vehstate::engineAtStart(true, e), "D8: and one left running with it on");
        vehstate::EngineWatch w;
        check(!w.set(false, false, false, 1000), "D8: off as its owner's: left alone");
        check(w.set(false, true, false, 2000) && !w.set(false, true, false, 3000) && w.set(false, true, false, 3500),
              "D8: running against its owner's: turned off, again after 1.5 s");
        check(w.set(false, true, false, 5000) && !w.set(false, true, false, 9000), "D8: three times, then left as it is");
        check(!w.set(true, false, true, 9500) && w.set(true, false, false, 9600), "D8: not while someone gets in; then on");
        check(!w.set(true, true, false, 9700) && w.tries == 1 && !w.set(true, true, false, 19700) && w.tries == 0, "D8: it held");
    }
    // K5: the landing gear.
    check(vehstate::gearUp(1) && vehstate::gearUp(3) && !vehstate::gearUp(0) && !vehstate::gearUp(2) && !vehstate::gearUp(4),
          "K5: up and going up");
    check(vehstate::gearOrder(true, 0, false, false) == 1 && vehstate::gearOrder(true, 2, true, false) == 1 &&
              vehstate::gearOrder(true, 0, false, true) == 3 && vehstate::gearOrder(true, 1, true, false) == -1 &&
              vehstate::gearOrder(true, 4, false, false) == -1,
          "K5: raised as its pilot's, at once on a copy just made, and a broken one left");
    {
        using vehstate::GearWatch;
        // A jet taking off near us: held first, told once it is in full simulation, let go when its gear is up.
        GearWatch g;
        check(!g.busy(false) && g.busy(true), "a gear nobody raised is left alone");
        auto s = g.step(true, 0, false, true, -1, 1000);
        check(s.hold == 1 && s.order == -1 && g.held, "a copy is held in full simulation before its gear moves");
        s = g.step(true, 0, false, true, 1, 1100);
        check(s.order == -1 && s.hold == -1, "its gear waits while it is simplified: the game would shut it at once");
        s = g.step(true, 0, false, true, 0, 1200);
        check(s.order == 1, "in full simulation its gear is told to go up, moving");
        check(g.step(true, 0, false, true, 0, 1300).order == -1 && g.step(true, 0, false, true, 0, 1700).order == 1,
              "one that has not started (a wheel on the ground) is told again half a second later");
        s = g.step(true, 1, false, true, 0, 2000);
        check(s.order == -1 && s.hold == -1 && g.held, "held while it moves");
        s = g.step(true, 3, false, true, 0, 6000);
        check(s.hold == 0 && s.order == -1 && !g.held && g.raised, "let go once it is up");
        check(g.step(true, 3, false, true, -1, 9000).hold == -1, "and not held again");
        // Down again: the same, and then it is nobody's.
        check(g.step(false, 3, false, true, -1, 20000).hold == 1 && g.step(false, 3, false, true, 0, 20100).order == 0 && g.raised,
              "it comes down the same way");
        check(g.step(false, 2, false, true, 0, 20200).hold == -1 && g.held, "held while it comes down");
        check(g.step(false, 0, false, true, 0, 24000).hold == 0 && !g.busy(false), "down: let go");
        // One that never becomes full is told anyway after 2 s, and not held for ever.
        GearWatch f;
        f.step(true, 0, false, true, -1, 1000);
        check(f.step(true, 0, false, true, 1, 2900).order == -1 && f.step(true, 0, false, true, 1, 3000).order == 1,
              "one that stays simplified is told after two seconds");
        check(f.step(true, 0, false, true, 1, 13000).hold == 0 && !f.held, "and held twelve seconds at most");
        check(f.step(true, 0, false, true, -1, 13100).hold == -1 && f.step(true, 0, false, true, -1, 16100).order == 1,
              "then told every three seconds, as before");
        check(f.step(false, 0, false, true, -1, 17000).hold == -1, "nothing to do for one already down");
        // Far away or just made: as before.
        GearWatch away;
        s = away.step(true, 0, false, false, -1, 1000);
        check(s.order == 1 && s.hold == -1, "one too far to be seen is told and not held");
        GearWatch made;
        s = made.step(true, 0, true, true, -1, 1000);
        check(s.order == 3 && s.hold == -1, "a copy just made has its gear put up at once");
        // Its pilot changes his mind half way.
        GearWatch t;
        t.step(true, 0, false, true, -1, 1000);
        t.step(true, 0, false, true, 0, 1100);
        t.step(true, 1, false, true, 0, 1200);
        check(t.step(false, 1, false, true, 0, 2000).order == 0 && t.held, "turned round half way, still held");
    }
    check(vehstate::gearOrder(false, 3, true, false) == 0 && vehstate::gearOrder(false, 3, false, false) == -1 &&
              vehstate::gearOrder(false, 2, true, false) == -1,
          "K5: let down again only where we raised it");
    // D11: parts that came off.
    {
        vehstate::State a, b, back;
        a.flags2 = b.flags2 = vehstate::kBodyKnown | vehstate::kRadioKnown;
        a.radioStation = b.radioStation = 3;
        a.flags3 = b.flags3 = vehstate::kEngineKnown;
        b.loose = 0x1003;  // both bumpers and the last one
        const auto whole = vehstate::data(a), lost = vehstate::data(b);
        check(lost.size() == whole.size() + 2 && vehstate::read(lost, back) && back == b, "D11: they go and come back the same");
        check(vehstate::read(whole, back) && back == a, "D11: nothing is added for a whole one");
        check(vehstate::differs(a, b) && vehstate::intact(a) && !vehstate::intact(b), "D11: losing one is sent, and said again");
        auto cut = lost;
        cut.pop_back();
        check(vehstate::read(cut, back) && back == a, "D11: cut short: taken as not said");
        check(!vehstate::looseRepair(0, a) && !vehstate::looseRepair(0x1003, b) && vehstate::looseRepair(0x1003, a),
              "D11: whole again: the copy is repaired");
        a.parts[vehstate::kBody] = 200;
        check(!vehstate::looseRepair(0x1003, a), "D11: not while its owner's is damaged");
        check(vehstate::kLooseCount <= 16, "D11: one bit each");
    }
    // D12: windows rolled down.
    {
        vehstate::State a, back;
        a.flags2 = vehstate::kBodyKnown;
        a.parts[vehstate::kWindows] = 0x07;
        a.rolled = 0x05;
        for (uint16_t loose : {0, 0x1003}) {
            a.loose = loose;
            const auto sent = vehstate::data(a);
            check(sent.size() == vehstate::kSize + 4u + (loose ? 2 : 0) && vehstate::read(sent, back) && back == a,
                  "D12: rolled down goes and comes back, with parts off and without");
            auto cut = sent;
            cut.pop_back();
            check(vehstate::read(cut, back) && !back.rolled && back.loose == loose, "D12: cut short: gone, as before");
        }
        vehstate::State gone = a;
        gone.rolled = 0;
        check(vehstate::differs(a, gone), "D12: the difference is sent");
        check(vehstate::rolledDown(0x01, 0, 0, true) == 0x01 && vehstate::rolledDown(0x01, 0, 0, false) == 0,
              "D12: gone with no glass broken: rolled down; else broken");
        check(vehstate::rolledDown(0x03, 0x01, 0x01, false) == 0x01, "D12: one shot while another is down: that one is broken");
        check(vehstate::rolledDown(0x03, 0x01, 0, true) == 0x02, "D12: one missing from before stays missing");
        check(vehstate::rolledDown(0, 0x03, 0x03, true) == 0, "D12: up again");
    }
    // D17: the mud, after everything else.
    {
        vehstate::State a, back;
        a.flags2 = vehstate::kBodyKnown;
        a.flags3 = vehstate::kEngineKnown | vehstate::kMudKnown;
        a.mud = 11;
        a.dirt = 3;
        a.parts[vehstate::kWindows] = 0x03;
        for (uint16_t loose : {0, 0x1003})
            for (uint8_t rolled : {0, 0x02}) {
                a.loose = loose;
                a.rolled = rolled;
                const auto sent = vehstate::data(a);
                check(sent.size() == vehstate::kSize + 4u + (loose ? 2 : 0) + (rolled ? 1 : 0) && sent.back() == 11 &&
                          vehstate::read(sent, back) && back == a,
                      "D17: mud goes and comes back, with parts off and windows down and without");
                auto cut = sent;
                cut.pop_back();
                check(vehstate::read(cut, back) && !back.mud && !(back.flags3 & vehstate::kMudKnown) && back.loose == loose &&
                          back.rolled == rolled && back.dirt == 3,
                      "D17: cut short: mud not said, the rest as it is");
            }
        vehstate::State clean = a;
        clean.mud = 0;
        check(vehstate::differs(a, clean) && vehstate::read(vehstate::data(clean), back) && (back.flags3 & vehstate::kMudKnown),
              "D17: washed is told, and said");
    }
    // D4: a plane's and a helicopter's lights for flying, at the very end.
    {
        vehstate::State a, back;
        a.flags2 = vehstate::kBodyKnown;
        a.parts[vehstate::kWindows] = 0x03;
        for (uint8_t flight : {1, 2, 3})
            for (uint8_t mud : {uint8_t(0), vehstate::kMudKnown})
                for (uint8_t rolled : {0, 0x02}) {
                    a.flight = flight;
                    a.flags3 = static_cast<uint8_t>(vehstate::kEngineKnown | mud);
                    a.mud = mud ? 9 : 0;
                    a.rolled = rolled;
                    auto sent = vehstate::data(a);
                    check(sent.back() == flight && vehstate::read(sent, back) && back == a, "D4: the lights for flying go and come back");
                    sent.pop_back();
                    check(vehstate::read(sent, back) && !back.flight && back.mud == a.mud && back.rolled == rolled, "D4: not said: off, the rest as it is");
                }
        vehstate::State off = a;
        off.flight = 0;
        check(vehstate::differs(a, off) && vehstate::data(off).size() + 1 == vehstate::data(a).size(), "D4: put out is told, by saying nothing");
        vehstate::FlightLights f;
        uint8_t on = 0, out = 0;
        f.step(0, 3, 1000, on, out);
        check(!on && !out && !f.lit(), "D4: lights we did not light are left on");
        f = {};
        f.step(1, 0, 2000, on, out);
        check(on == 1 && !out && f.lit() == 1, "D4: the low one alone");
        f.step(3, 1, 2100, on, out);
        check(on == 2 && !out && f.lit() == 3, "D4: then the other, at once");
        f.step(2, 3, 2200, on, out);
        check(!on && out == 1, "D4: the low one out, the other stays");
        f.step(2, 2, 2300, on, out);
        check(!on && !out && f.lit() == 2, "D4: nothing more to do");
        check(vehstate::lightsDue(2, 0, 1010, 1000) && !vehstate::lightsDue(2, 2, 1010, 1000) && vehstate::lightsDue(2, 2, 2000, 1000),
              "D4: a driver's change is shown at once, a retry a second later");
    }
    // K4: the searchlight.
    {
        vehstate::RadioWatch r;
        check(!r.set(0, 1000), "D9: a new copy's radio is left alone");
        check(!r.set(4, 1000) && !r.set(5, 1300) && !r.set(5, 1600), "D9: not while its driver goes through the stations");
        check(r.set(5, 1700) && r.plays == 5 && !r.set(5, 9000), "D9: the one they stay on, once");
        check(!r.set(0, 9100) && r.set(0, 9500) && r.plays == 0, "D9: and off");
    }
    {
        vehstate::SearchlightWatch s;
        check(!s.set(false, true, 1000) && !s.set(false, false, 2000), "K4: one we did not light is left on");
        check(s.set(true, false, 3000) && s.lit && !s.set(true, true, 3100), "K4: lit as its pilot's, once");
        check(s.set(false, true, 4000) && !s.set(false, false, 4100) && !s.lit, "K4: and put out with it");
        check(!s.set(false, true, 9000), "K4: put out once, no longer ours");
        check(s.set(true, false, 10000) && s.set(true, false, 11500) && s.set(true, false, 13000) && !s.set(true, false, 20000),
              "K4: a copy with no such light is asked three times, no more");
    }
    vehstate::State lamp = body, lampBack;
    lamp.flags3 = vehstate::kSearchlight;
    check(vehstate::differs(body, lamp) && vehstate::read(vehstate::data(lamp), lampBack) && lampBack == lamp,
          "K4: a searchlight is sent, both ways");
    vehstate::State dirtier = body;
    dirtier.dirt = 10;
    check(vehstate::differs(body, dirtier), "D17: a step of dirt is sent");
    vehstate::State fire = body, fireBack;
    fire.flags3 = vehstate::kRoofDown | vehstate::kOnFire;
    check(vehstate::differs(body, fire) && vehstate::read(vehstate::data(fire), fireBack) && fireBack == fire &&
              (fireBack.flags3 & vehstate::kOnFire),
          "D14: a vehicle on fire is sent, both ways");
}

// vehstate.h alone: the node's bytes, what is worth sending and when only a repair will do.
void vehStateChecks() {
    vehstate::State a, b;
    a.parts[vehstate::kWindows] = 0xC0;
    a.flags = vehstate::kBurnout;
    a.preset = 0x01020304u;
    std::vector<uint8_t> d = vehstate::data(a);
    check(d.size() == vehstate::kSize && d[7] == 4 && d[10] == 1 && vehstate::read(d, b) && a == b, "veh state: 11 bytes both ways");
    check(!vehstate::read(std::vector<uint8_t>(10), b), "veh state: short data refused");
    vehstate::State whole, hurt;
    check(vehstate::intact(whole) && !vehstate::intact(a), "veh state: intact");
    // C12: broken here, not put there by us, not said by its owner, not told yet; only the six a VEHSTATE carries.
    check(vehstate::brokenHere(0b0111, 0b0001, 0b0010, 0) == 0b0100, "C12: only what broke here is told");
    check(vehstate::brokenHere(0b0100, 0, 0, 0b0100) == 0, "C12: told once");
    check(vehstate::brokenHere(0b0001, 0b0001, 0, 0) == 0, "C12: a window its owner just repaired is not a hit");
    check(vehstate::brokenHere(0xC0, 0, 0, 0) == 0, "C12: windows a VEHSTATE does not carry are not told");
    vehstate::HurtWatch hurtBy;
    hurtBy.look(240, true);
    check(hurtBy.tell(false) == 0 && hurtBy.tell(false) == 0, "C12: the first look at a copy's engine is no hit");
    hurtBy.look(220, true);
    check(hurtBy.tell(false) == 0 && hurtBy.tell(false) == 20 && hurtBy.tell(false) == 0, "C12: what we shot off is told once, a look later");
    hurtBy.look(200, false);
    check(hurtBy.tell(false) == 0 && hurtBy.tell(false) == 0, "C12: a crash is not our hit");
    hurtBy.put(150);
    hurtBy.look(150, true);
    hurtBy.look(250, true);
    check(hurtBy.tell(false) == 0 && hurtBy.tell(false) == 0, "C12: its owner's state put on the copy is not a hit, nor is a repair");
    hurtBy.look(100, true);
    check(hurtBy.tell(false) == 0 && hurtBy.tell(true) == 0 && hurtBy.tell(false) == 0, "C12: what our explosion did is its owner's game's");
    uint16_t last = 0;
    check(vehstate::turns({30, 10, 20}, last, 2) == std::vector<uint16_t>({10, 20}) && last == 20, "the street: a few at a time");
    check(vehstate::turns({30, 10, 20}, last, 2) == std::vector<uint16_t>({30, 10}), "the street: round and round");
    check(vehstate::turns({40}, last, 2) == std::vector<uint16_t>({40}) && vehstate::turns({}, last, 2).empty(), "the street: few cars, or none");
    check(!vehstate::smashLive(1500) && vehstate::smashLive(vehstate::kSmashAfterMs),
          "C12: a copy just made has its windows removed, a live one smashed");
    vehstate::State lit, back;
    lit.flags = vehstate::kLightsKnown | vehstate::kLights | vehstate::kHighBeams;
    check(vehstate::data(lit)[6] == 0x46 && vehstate::read(vehstate::data(lit), back) && back == lit, "veh state: the lights bits");
    check(vehstate::differs(whole, lit) && vehstate::intact(lit), "veh state: lights are sent and leave a car intact");
    hurt.parts[vehstate::kBody] = 243;
    check(!vehstate::differs(whole, hurt), "veh state: health under 8 off is not sent");
    hurt.parts[vehstate::kBody] = 242;
    check(vehstate::differs(whole, hurt), "veh state: health 8 off is");
    check(vehstate::needsRepair(hurt.parts, whole.parts) && !vehstate::needsRepair(whole.parts, hurt.parts),
          "veh state: only a repair gives health back");
    check(vehstate::needsRepair(a.parts, whole.parts) && !vehstate::needsRepair(a.parts, a.parts),
          "veh state: a window back is a repair, one missing on both sides is not");
    check(vehstate::health(1.f) == 250 && vehstate::health(0.f) == 0 && vehstate::health(0.5f) == 125 && vehstate::health(1000.f) == 250,
          "veh state: health 0..1 to 0..250");
    // Wrecked: one byte after the rest, read back; an older reader (11 or 19 bytes) gets the same state but the flag.
    vehstate::State wreck, wback;
    wreck.flags2 = vehstate::kWrecked;
    std::vector<uint8_t> wd = vehstate::data(wreck);
    check(wd.size() == vehstate::kSize + 1 && wd.back() == vehstate::kWrecked && vehstate::read(wd, wback) && wback == wreck,
          "veh state: wrecked, 12 bytes both ways");
    check(vehstate::differs(whole, wreck) && !vehstate::intact(wreck), "veh state: a wreck is sent and is not intact");
    wreck.paintPri = 0x11223344u;
    wreck.flags = vehstate::kPaintKnown;  // as data() sends it
    wd = vehstate::data(wreck);
    check(wd.size() == vehstate::kSizePaint + 1 && vehstate::read(wd, wback) && wback == wreck, "veh state: wrecked after the paint");
    vehstate::State plain;
    check(vehstate::data(plain).size() == vehstate::kSize && vehstate::read(vehstate::data(plain), wback) && wback.flags2 == 0,
          "veh state: not wrecked, the 11 bytes as before");
    // Paint: what the game's slot reader answers, both items on the wire, and when a copy is painted.
    const uint32_t slot = 0xFDB508CBu;
    check(vehstate::paintItem(0x11223344u, slot) == 0x11223344u && vehstate::paintItem(0, slot) == 0 &&
              vehstate::paintItem(0xFFFFFFFFu, slot) == 0 && vehstate::paintItem(slot, slot) == 0,
          "veh paint: an empty slot, no vehicle and no answer are not items");
    vehstate::State painted, pback;
    painted.paintPri = 0x11223344u;
    painted.paintSec = 0x99AABBCCu;
    wd = vehstate::data(painted);
    check(wd.size() == vehstate::kSizePaint && vehstate::read(wd, pback) && pback.paintPri == painted.paintPri &&
              pback.paintSec == painted.paintSec && vehstate::differs(whole, painted),
          "veh paint: both items, 19 bytes both ways");
    check(vehstate::paintDiffers(0, 0, 1, 0) && vehstate::paintDiffers(1, 3, 1, 2) && !vehstate::paintDiffers(1, 2, 1, 2) &&
              !vehstate::paintDiffers(1, 2, 1, 0) && !vehstate::paintDiffers(1, 2, 0, 0),
          "veh paint: a copy is painted only for an item its driver has");
}

// latent.h alone (the same cases as proto/src/latent.rs): whole, at the rate, and bad pieces dropped.
void latentChecks() {
    latent::Outbox out;
    latent::Inbox in;
    std::vector<uint8_t> big(50000), got, small(700, 7);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * 7);
    check(out.push(big, 10000) && out.push(small, 1000000), "latent: two events queued");
    std::vector<std::vector<uint8_t>> whole;
    uint64_t t = 1000;
    for (; !out.empty() && t < 100000; t += 50)
        for (const auto& piece : out.pump(t, 0))
            if (in.push(piece, got)) whole.push_back(got);
    check(whole.size() == 2 && whole[0] == small && whole[1] == big, "latent: both arrive whole, the small one first");
    check(t - 1000 >= 4800 && t - 1000 <= 5300, "latent: 50 000 bytes at 10 000/s take 5 s");
    check(!out.push({}, 0) && !out.push(std::vector<uint8_t>(latent::kMaxBlob + 1), 0), "latent: empty and too big refused");
    check(out.push(big, 1000000), "latent: queued again");
    check(out.pump(0, latent::kWindow).empty(), "latent: waits while the lane is full");
    auto p = out.pump(10, 0);
    check(p.size() > 2 && !in.push(p[0], got) && !in.push(p[2], got) && !in.push(p[1], got), "latent: a gap drops the transfer");
}

// A two-socket round trip dedicated to tuning. B delays its hello until A has
// a confirmed revision, then takes the wheel without changing the network ID.
void tuningTest(Client& a, Client& b) {
    tuning::Equipment kit{0x4892BE1F9E76DE37ull, 0x03033181u, 0, {0xAFF3DE1Bu, 0x6AB34D2Du, 0x97D0038Bu}};
    // Synthetic payloads. Exercise high-bit IDs, strict lengths and the 2048-part limit.
    for (uint32_t i = 1; kit.installed.size() < tuning::kMaxInstalled; ++i) kit.installed.push_back(i);
    auto packet = vehicleTuning(12, 0, 1, kit);
    uint16_t net, epoch;
    uint32_t revision;
    tuning::Equipment decoded;
    auto parse = [&] { return readVehicleTuning(packet, net, epoch, revision, decoded); };
    check(packet.size() == 8218 && parse() && net == 12 && epoch == 0 && revision == 1 &&
          decoded.installed == kit.installed, "tuning: maximum packet preserves part order");
    packet.pop_back();
    check(!parse(), "tuning: truncated packet rejected");
    kit.installed.resize(153);
    packet = vehicleTuning(12, 0, 1, kit);
    std::memcpy(packet.data() + 30, packet.data() + 26, 4);
    check(!parse(), "tuning: duplicate installed hash rejected");

    uint64_t lastMove = 0;
    auto waitFor = [&](const char* description, auto ready) {
        const uint64_t deadline = nowMs() + 7000;
        while (!ready() && nowMs() < deadline) {
            const uint64_t now = nowMs();
            a.receive(now);
            b.receive(now);
            if (now - lastMove >= 50) {
                Pose p{};
                p.pos[0] = -2023; p.pos[1] = -5686; p.pos[2] = 3;
                a.move(p, now);
                b.move(p, now);
                if (a.car) {
                    Client& owner = b.owners.count(a.car) && b.owners.at(a.car).first == b.id ? b : a;
                    owner.move(p, now, a.car);
                }
                lastMove = now;
            }
            a.tick(now);
            b.tick(now);
            Sleep(5);
        }
        bool ok = ready() && !a.badTuning && !b.badTuning;
        check(ok, description);
        return ok;
    };
    if (!waitFor("tuning: both clients joined", [&] { return a.id >= 0 && b.id >= 0; })) return;
    for (Client* peer : {&a, &b}) {
        if (g_phase0) peer->blob(41, {static_cast<uint8_t>(NET_BATCH | NET_QUANT | NET_DELTA | NET_TOKEN)});
        peer->blob(10, {}); // HELLO_VEHICLES
    }
    if (!waitFor("tuning: both negotiated vehicles", [&] { return a.vehicles && b.vehicles; })) return;
    a.blob(KIND_HELLO_TUNING, {});
    Item claim;
    claim.kind = ITEM_CLAIM;
    claim.local = 1;
    claim.entityKind = ENTITY_VEHICLE;
    a.tx.push(claim);
    if (!waitFor("tuning: owner negotiated and claimed car", [&] { return a.tuningReady && a.car; })) return;
    Item appearance;
    appearance.kind = ITEM_NODE;
    appearance.net = a.car;
    appearance.node = NODE_APPEARANCE;
    appearance.version = 1;
    appearance.data.resize(16);
    std::memcpy(appearance.data.data(), &kit.model, 8);
    a.tx.push(appearance);
    if (!waitFor("tuning: B sees the car before negotiation", [&] {
        auto it = b.remotes.find(a.car);
        return it != b.remotes.end() && it->second.model == kit.model && !it->second.samples.empty();
    })) return;

    const auto first = vehicleTuning(a.car, 0, 1, kit);
    a.blob(KIND_TUNING, first);
    if (!waitFor("tuning: owner received the 153-part echo", [&] {
        return !a.tuningIn.empty() && a.tuningIn.back() == first;
    })) return;
    check(b.tuningIn.empty() && b.tuningPart.empty(), "tuning: no unsolicited data for a legacy peer");
    b.blob(KIND_HELLO_TUNING, {});
    if (!waitFor("tuning: delayed negotiation replays the current revision", [&] {
        return b.tuningReady && !b.tuningIn.empty() && b.tuningIn.back() == first;
    })) return;

    b.blob(KIND_TUNING, vehicleTuning(a.car, 0, 2, kit)); // not the owner
    a.blob(KIND_TUNING, vehicleTuning(a.car, 1, 2, kit)); // wrong epoch
    a.blob(KIND_TUNING, vehicleTuning(a.car, 0, 3, kit)); // skipped revision
    auto other = kit;
    other.model ^= 1;
    a.blob(KIND_TUNING, vehicleTuning(a.car, 0, 2, other));
    if (!waitFor("tuning: server acknowledged rejected inputs", [&] {
        return a.tx.pending.empty() && b.tx.pending.empty();
    })) return;
    for (uint32_t i = 1000; kit.installed.size() < 512; ++i) kit.installed.push_back(i);
    const auto large = vehicleTuning(a.car, 0, 2, kit);
    a.blob(KIND_TUNING, large);
    if (!waitFor("tuning: only the valid 512-part revision reached both peers", [&] {
        return a.tuningIn.back() == large && b.tuningIn.back() == large;
    })) return;
    for (Client* peer : {&a, &b})
        check(std::all_of(peer->tuningIn.begin(), peer->tuningIn.end(),
                          [&](const auto& m) { return m == first || m == large; }),
              "tuning: no invalid revision entered the stream");

    b.blob(12, {static_cast<uint8_t>(a.car), static_cast<uint8_t>(a.car >> 8), 0xFF, 1}); // driver seat
    if (!waitFor("tuning: new owner gets equipment before publishing", [&] {
        return b.epochOf(a.car) && b.owners.at(a.car).first == b.id &&
               b.tuningIn.back() == vehicleTuning(a.car, b.epochOf(a.car), 2, kit);
    })) return;
    kit.installed.resize(152);
    const auto finalState = vehicleTuning(a.car, b.epochOf(a.car), 3, kit);
    b.blob(KIND_TUNING, finalState);
    waitFor("tuning: new owner's removal reaches previous owner and echoes back", [&] {
        return a.tuningIn.back() == finalState && b.tuningIn.back() == finalState;
    });
}

}  // namespace

constexpr uint64_t kPistol = 0x1B06D571;

int main(int argc, char** argv) {
    std::string addr = "127.0.0.1:7799";
    bool testTuning = false, explicitLoss = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--phase0") g_phase0 = true;
        else if (arg == "--tuning-test") testTuning = true;
        else if (arg.find(':') != std::string::npos) addr = arg;
        else if (arg != "loss") { g_loss = atof(arg.c_str()); explicitLoss = true; }
    }
    std::string host = addr.substr(0, addr.find(':')), port = addr.substr(addr.find(':') + 1);
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    Client a, b, joiner;  // C joins at 10 s
    a.label = "A", b.label = "B", joiner.label = "C";
    if (!open(a, host.c_str(), port.c_str()) || !open(b, host.c_str(), port.c_str()) || !open(joiner, host.c_str(), port.c_str())) return 2;
    if (testTuning && !explicitLoss) g_loss = 0;
    printf("wire_test against %s, %.0f %% loss each way\n", addr.c_str(), g_loss * 100);
    if (testTuning) {
        tuningTest(a, b);
        for (Client* peer : {&a, &b}) {
            if (peer->id >= 0) peer->sendRaw(Writer(BYE));
        }
        return fails ? 1 : 0;
    }
    latentChecks();
    vehStateChecks();
    spinChecks();
    phase0AndPolishChecks();

    const uint64_t model = 0xFBF1DAE41545B75Dull;
    uint64_t start = nowMs(), lastMove = 0;
    int jumps = 0;
    bool modelSet = false;
    int plateSent = 0;
    const std::pair<uint16_t, std::string> firstPlate{1, "A 0001"};
    std::vector<uint32_t> jumpTimes;
    while (nowMs() - start < 15000) {
        uint64_t now = nowMs();
        a.receive(now);
        b.receive(now);
        if (a.id >= 0 && !modelSet) {
            Item it;
            it.kind = ITEM_NODE;
            it.net = static_cast<uint16_t>(a.id);
            it.node = NODE_APPEARANCE;
            it.version = 1;
            it.data.resize(16, 0);
            std::memcpy(it.data.data(), &model, 8);
            a.tx.push(it);
            Item claim;  // and a car of A's
            claim.kind = ITEM_CLAIM;
            claim.local = 1;
            claim.entityKind = ENTITY_VEHICLE;
            a.tx.push(claim);
            modelSet = true;
        }
        static bool helloV[2] = {false, false};
        if (a.id >= 0 && !helloV[0]) {
            if (g_phase0) {
                a.tx.rtoMode = a.tx.fastRetransmit = true;
                a.blob(41, {static_cast<uint8_t>(NET_BATCH | NET_QUANT | NET_DELTA | NET_TOKEN)});
            }
            a.blob(KIND_HELLO_PLATES, {});
            a.blob(10, {});
            a.blob(KIND_HELLO_VEH_HITS, {});
            a.blob(16, {});
            helloV[0] = true;
        }
        if (b.id >= 0 && !helloV[1]) {
            if (g_phase0) {
                b.tx.rtoMode = b.tx.fastRetransmit = true;
                b.blob(41, {static_cast<uint8_t>(NET_BATCH | NET_QUANT | NET_DELTA | NET_TOKEN)});
            }
            b.blob(KIND_HELLO_PLATES, {});
            b.blob(10, {});
            b.blob(KIND_HELLO_VEH_HITS, {});
            b.blob(16, {});
            helloV[1] = true;
        }
        // PvP (only with a server that answered HELLO_COMBAT): at 11 s A hits B twice (the second over the cap),
        // itself, and C (who never said HELLO_COMBAT).
        static bool hitsSent = false;
        if (!hitsSent && a.combat && b.combat && now - start > 11000) {
            a.hit(static_cast<uint16_t>(b.id), 30, kPistol);
            a.hit(static_cast<uint16_t>(a.id), 30, kPistol);
            a.hit(static_cast<uint16_t>(b.id), 900, kPistol);
            if (joiner.id >= 0) a.hit(static_cast<uint16_t>(joiner.id), 30, kPistol);
            hitsSent = true;
        }
        // C12 (only with a server that answered): at 4 s, while A owns its car, B breaks window 0 and tyre 1 on its copy
        // and tells the server; A "breaks" window 2 on its own car the same way (no one to tell).
        static bool vehHitSent = false;
        if (!vehHitSent && a.vehHits && b.vehHits && a.car && now - start > 4000) {
            const uint8_t lo = static_cast<uint8_t>(a.car & 0xFF), hi = static_cast<uint8_t>(a.car >> 8);
            b.blob(KIND_VEH_HIT, {lo, hi, 0x01, 0x02});
            a.blob(KIND_VEH_HIT, {lo, hi, 0x04, 0x00});
            vehHitSent = true;
        }
        // Vehicles handed over (only with a server that answered): at 5 s B asks for the wheel of A's car (A drives:
        // refused) and for seat 0 (given); at 8 s A gets out and B gets up and asks for the wheel (given: B drives it).
        auto seatAsk = [](Client& c, uint16_t net, int seat, uint8_t take) {
            c.blob(12, {static_cast<uint8_t>(net & 0xFF), static_cast<uint8_t>(net >> 8), static_cast<uint8_t>(static_cast<int8_t>(seat)), take});
        };
        static int stage = 0;
        static uint64_t lastWheelAsk = 0;
        uint64_t el = now - start;
        if (b.vehicles && a.car && stage == 0 && el > 5000) {
            seatAsk(b, a.car, -1, 1);
            seatAsk(b, a.car, 0, 1);
            stage = 1;
        }
        if (b.vehicles && a.car && stage == 1 && el > 8000) {
            Item out;  // A gets out
            out.kind = ITEM_NODE;
            out.net = static_cast<uint16_t>(a.id);
            out.node = NODE_VEHICLE;
            out.version = 3;
            out.data = {0, 0, 0};
            a.tx.push(out);
            seatAsk(b, a.car, 0, 0);  // B leaves seat 0 and asks for the wheel
            seatAsk(b, a.car, -1, 1);
            stage = 2;
            lastWheelAsk = now;
        }
        // B's request and A's "got out" travel on different connections, so under loss the request can reach the
        // server first and be refused. A game asks again (seatStep); so does B, until it drives the car.
        if (stage == 2 && !(b.owners.count(a.car) && b.owners[a.car].first == b.id) && now - lastWheelAsk > 700) {
            seatAsk(b, a.car, -1, 1);
            lastWheelAsk = now;
        }
        static bool inCar = false;
        if (a.car && !inCar) {  // A drives its car: the VEHICLE node says so
            Item it;
            it.kind = ITEM_NODE;
            it.net = static_cast<uint16_t>(a.id);
            it.node = NODE_VEHICLE;
            it.version = 2;
            it.data = {static_cast<uint8_t>(a.car & 0xFF), static_cast<uint8_t>(a.car >> 8), 0xFF};
            a.tx.push(it);
            inCar = true;
        }
        if (now - lastMove >= 50) {
            float t = static_cast<float>(now - start) / 1000.0f;
            Pose p;
            p.pos[0] = -2023.0f + t;
            p.pos[1] = -5686.0f;
            p.pos[2] = 3.0f;
            p.vel[0] = 1.0f;
            p.flags = 1;
            a.move(p, now);
            bool bDrives = a.car && b.owners.count(a.car) && b.owners[a.car].first == b.id;
            if (a.car && !bDrives) {
                Pose c = p;
                c.rot[0] = 2.5f;
                c.rot[1] = -1.25f;
                c.hasSpin = true;
                c.spin[2] = 0.75f;
                a.move(c, now, a.car);
            }
            if (bDrives) {  // B's game simulates it now: it reports it, with the epoch the server gave
                Pose c = p;
                c.pos[0] += 100.0f;
                c.hasSpin = true;
                c.spin[0] = 0.125f;
                c.spin[2] = -0.5f;
                b.move(c, now, a.car);
            }
            Pose q = p;
            q.pos[0] += 5.0f;
            b.move(q, now);
            lastMove = now;
        }
        // Ten jumps, one every 400 ms, from second 3.
        if (a.id >= 0 && now - start > 3000 && jumps < 10 && now - start > 3000 + static_cast<uint64_t>(jumps) * 400) {
            Item it;
            it.kind = ITEM_EVENT;
            it.net = static_cast<uint16_t>(a.id);
            it.t = a.clock.serverNow(now);
            it.event = EVENT_JUMP;
            it.data = {static_cast<uint8_t>(jumps + 1)};
            a.tx.push(it);
            jumpTimes.push_back(it.t);
            ++jumps;
        }
        // Animation sync at 6 s: A gets into its car (MOTION node) and punches B (EVENT_MELEE start and end).
        static bool animSent = false;
        if (a.id >= 0 && b.id >= 0 && a.car && !animSent && now - start > 11000) {
            anim::MotionNode m;
            m.motion = anim::M_RUN;
            m.bits = anim::MB_ENTERING;
            m.enterNet = a.car;
            m.enterSeat = -1;
            Item it;
            it.kind = ITEM_NODE;
            it.net = static_cast<uint16_t>(a.id);
            it.node = anim::NODE_MOTION;
            it.version = 1;
            it.data = anim::motionData(m);
            a.tx.push(it);
            for (uint8_t phase : {uint8_t{1}, uint8_t{0}}) {
                anim::Melee me;
                me.phase = phase;
                me.target = static_cast<uint16_t>(b.id);
                me.weapon = 0xA2719263ull;
                me.action = phase ? 0x25DB9DECu : 0;  // the blow, and the animations its game plays it from
                me.clips = phase ? 0x74B3B3EFu : 0;
                Item ev;
                ev.kind = ITEM_EVENT;
                ev.net = static_cast<uint16_t>(a.id);
                ev.t = a.clock.serverNow(now);
                ev.event = anim::EVENT_MELEE;
                ev.data = anim::meleeData(me);
                a.tx.push(ev);
            }
            animSent = true;
        }
        // VEHSTATE: A says its car's state once it has it; B, once it drives it, says its own.
        static int vehSent = 0;
        if (a.car && vehSent == 0 && now - start > 2000) {
            vehstate::State st;
            st.parts[vehstate::kDoorsOpen] = 1;
            st.parts[vehstate::kBody] = 200;
            st.preset = 0xCAFE1234u;
            a.sendState(a.car, st);
            vehSent = 1;
        }
        if (vehSent == 1 && b.owners.count(a.car) && b.owners[a.car].first == b.id && b.veh.count(a.car)) {
            vehstate::State st = b.veh[a.car].second;
            st.parts[vehstate::kTyres] = 2;
            st.flags = vehstate::kBurnout;
            b.sendState(a.car, st);
            vehSent = 2;
        }
        // Under loss the plate handshake or the initial plate can arrive after VEHSTATE.
        if (plateSent == 0 && a.car && a.plates) {
            a.sendPlate(a.car, firstPlate.first, firstPlate.second);
            plateSent = 1;
        }
        if (plateSent == 1 && b.plates && b.owners.count(a.car) && b.owners[a.car].first == b.id
            && a.plate[a.car] == firstPlate && b.plate[a.car] == firstPlate) {
            b.sendPlate(a.car, 2, "B 0002");
            plateSent = 2;
        }
        // OUTFIT: A says what it wears (40 items, two nodes) once it has an id, and 5 s in, a list of 3 (one node).
        static int outfitSent = 0;
        if (a.id >= 0 && outfitSent == 0 && now - start > 1500) {
            outfit::List l;
            for (uint32_t i = 0; i < 40; ++i) l.push_back({0xC0DE0000u + i, i % 4});
            a.sendOutfit(l);
            outfitSent = 1;
        }
        if (outfitSent == 1 && now - start > 5000) {
            a.sendOutfit({{0xBEEF0001u, 0}, {0xBEEF0002u, 1}, {0xBEEF0003u, 2}});
            outfitSent = 2;
        }
        a.tick(now);
        b.tick(now);
        if (now - start > 10000) {
            joiner.receive(now);
            static bool asked = false;
            if (joiner.id >= 0 && !asked) {
                joiner.blob(KIND_HELLO_PLATES, {});
                asked = true;
            }
            joiner.tick(now);
        }
        Sleep(5);
    }

    printf("results:\n");
    if (b.vehicles) {
        uint16_t car = a.car;
        check(a.vehicles, "both are told the server hands vehicles over");
        if (a.vehHits || b.vehHits) {
            const std::vector<uint8_t> hit{static_cast<uint8_t>(car & 0xFF), static_cast<uint8_t>(car >> 8), 0x01, 0x02};
            check(a.vehHits && b.vehHits, "C12: both are told the server passes vehicle hits on");
            check(a.vehHitsIn.size() == 1 && a.vehHitsIn[0] == hit, "C12: A, the car's owner, is told what B broke on it");
            check(b.vehHitsIn.empty(), "C12: B is told nothing, nor is A of its own");
        } else {
            printf("  (the server does not pass vehicle hits on: those checks skipped)\n");
        }
        if (a.plates || b.plates || joiner.plates) {
            const std::pair<uint16_t, std::string> latest{2, "B 0002"};
            check(a.plates && b.plates && joiner.plates, "all three clients negotiated vehicle plates");
            check(a.plate[car] == latest && b.plate[car] == latest, "B inherits A's plate and changes it for both");
            check(joiner.plate[car] == latest, "C joins after handover with the latest plate");
        }
        bool takenRefused = false;
        for (auto& r : b.refused) takenRefused |= r.first == -1 && r.second == 1;
        check(takenRefused, "B is refused the wheel while A drives");
        check(b.owners.count(car) && b.owners[car].first == b.id && b.owners[car].second == 1, "B drives A's car after A got out (epoch 1)");
        check(a.owners.count(car) && a.owners[car].first == b.id, "A is told B drives it");
        check(a.seats.count({car, -1}) && a.seats[{car, -1}] == b.id, "A is told B sits at the wheel");
        auto c = a.remotes.find(car);
        check(c != a.remotes.end() && !c->second.samples.empty() && c->second.samples.back().second.pos[0] > -2023.0f + 50.0f,
              "A sees the poses B sends of it");
        const Pose* last = c != a.remotes.end() && !c->second.samples.empty() ? &c->second.samples.back().second : nullptr;
        check(last && last->hasSpin && last->spin[0] == 0.125f && last->spin[1] == 0.0f && last->spin[2] == -0.5f,
              "A sees the spin B sends of it (the snapshot's tail)");
        check(a.badTails == 0 && b.badTails == 0, "every spin tail read");
    } else {
        printf("  (the server does not hand vehicles over: those checks skipped)\n");
    }
    check(a.id >= 0 && b.id >= 0, "both welcomed");
    auto f = b.remotes.find(static_cast<uint16_t>(a.id));
    check(f != b.remotes.end(), "B knows A");
    if (f != b.remotes.end()) {
        const Remote& r = f->second;
        check(r.name == "cppA", "B has A's name");
        check(r.model == model, "B has A's model");
        check(r.samples.size() > 20, "B gets A's poses");
        check(a.car != 0, "A got a network id for its car");
        // With a server that hands vehicles over, B drives A's car by the end (checked below).
        if (!b.vehicles) {
            auto c = b.remotes.find(a.car);
            check(c != b.remotes.end() && c->second.kind == ENTITY_VEHICLE && c->second.owner == a.id, "B knows A's car, A's");
            check(c != b.remotes.end() && !c->second.samples.empty() && c->second.samples.back().second.rot[0] == 2.5f &&
                      c->second.samples.back().second.rot[1] == -1.25f,
                  "the car's pitch and roll arrive");
            check(r.vehNet == a.car && r.seat == -1, "B knows A drives it");
        }
        bool ordered = r.events.size() == 10;
        for (size_t i = 0; ordered && i < r.events.size(); ++i) ordered = r.events[i].second == i + 1;
        check(ordered, "B got the 10 jumps once each, in order");
        check(r.haveMotion && r.motion.motion == anim::M_RUN && (r.motion.bits & anim::MB_ENTERING) && r.motion.enterNet == a.car &&
                  r.motion.enterSeat == -1,
              "B knows A gets into its car (MOTION node)");
        check(r.melee.size() == 2 && r.melee[0].phase == 1 && r.melee[1].phase == 0 && r.melee[0].target == b.id &&
                  r.melee[0].weapon == 0xA2719263ull,
              "B got A's punch, start and end (EVENT_MELEE)");
        check(r.melee.size() == 2 && r.melee[0].action == 0x25DB9DECu && r.melee[0].clips == 0x74B3B3EFu && !r.melee[1].action &&
                  !r.melee[1].clips,
              "with the move and its animations as they were sent");
        int32_t worst = 0;
        for (size_t i = 0; i < r.events.size() && i < jumpTimes.size(); ++i)
            worst = std::max(worst, std::abs(tdiff(r.events[i].first, jumpTimes[i])));
        check(worst == 0, "each jump keeps the moment it happened");
        if (!r.samples.empty()) {
            int32_t lag = tdiff(b.clock.serverNow(nowMs()), r.samples.back().first);
            printf("        newest pose of A is %d ms old on B's clock (rtt %d ms)\n", lag, b.clock.rttMs);
            check(lag >= -20 && lag < 400, "A's poses are on B's clock");
        }
    }
    check(a.tx.pending.empty(), "everything A sent was acked");
    if (b.combat) {
        check(a.combat && b.pvpRule == 2, "both are told the server takes hits, rule on");
        bool ok = b.hurts.size() == 2 && b.hurts[0].from == a.id && b.hurts[0].damage == 30 && b.hurts[0].weapon == kPistol &&
                  b.hurts[1].damage == 250;
        check(ok, "B is hurt by A's two hits, once each, the second cut to 250");
        check(a.hurts.empty() && joiner.hurts.empty() && !joiner.combat, "a hit on oneself, or on a client that never said HELLO_COMBAT, goes nowhere");
    } else {
        printf("  (the server does not take hits: the PvP checks skipped)\n");
    }
    {
        auto seen = b.veh.find(a.car);
        check(seen != b.veh.end() && seen->second.second.preset == 0xCAFE1234u && seen->second.second.parts[vehstate::kDoorsOpen] == 1 &&
                  seen->second.second.parts[vehstate::kBody] == 200,
              "B gets A's VEHSTATE of its car");
        auto late = joiner.veh.find(a.car);
        check(joiner.id >= 0 && late != joiner.veh.end() && late->second.second.preset == 0xCAFE1234u,
              "C, who joined later, gets the car's VEHSTATE");
        if (b.vehicles) {
            check(late != joiner.veh.end() && late->second.first == 2 && late->second.second.parts[vehstate::kTyres] == 2 &&
                      late->second.second.flags == vehstate::kBurnout,
                  "C gets the newest one, sent by B after the hand-over");
            auto back = a.veh.find(a.car);
            check(back != a.veh.end() && back->second.first == 2, "A is told the state B sends");
        }
        auto worn = b.outfits.find(static_cast<uint16_t>(a.id));
        check(worn != b.outfits.end() && worn->second.size() == 3 && worn->second[2].hash == 0xBEEF0003u && worn->second[2].variant == 2,
              "B gets A's OUTFIT, the newest list");
        auto lateWorn = joiner.outfits.find(static_cast<uint16_t>(a.id));
        check(lateWorn != joiner.outfits.end() && lateWorn->second.size() == 3 && lateWorn->second[0].hash == 0xBEEF0001u,
              "C, who joined later, gets A's OUTFIT (its stale second part set apart)");
        Writer quit(BYE);
        joiner.sendRaw(quit);
    }

    if (g_phase0) {
        // A legacy request still includes NET_DELTA. The server reserves that bit and never answers it.
        const uint8_t want = NET_BATCH | NET_QUANT | NET_TOKEN;
        check(a.netCaps == want && b.netCaps == want, "Phase 0: both negotiated NET_BATCH|NET_QUANT|NET_TOKEN without NET_DELTA");
        check(a.sessionToken != 0 && b.sessionToken != 0 && a.sessionToken != b.sessionToken,
              "Phase 0: distinct non-zero per-session tokens assigned");
        check(a.tokenRx > 0 && b.tokenRx > 0, "Phase 0: TOKEN_WRAP datagrams exchanged live");
        check(a.quantSnaps > 0 && b.quantSnaps > 0, "Phase 0: SNAPSHOT_QUANT datagrams decoded live");
        check(a.batchRx > 0 && b.batchRx > 0, "Phase 0: REL_BATCH datagrams decoded live");
    }

    // A leaves (BYE three times: it may be lost): B is told.
    for (int i = 0; i < 3; ++i) {
        Writer w(BYE);
        a.sendRaw(w);
    }
    uint64_t t0 = nowMs();
    while (nowMs() - t0 < 4000 && !b.gone.count(static_cast<uint16_t>(a.id))) {
        b.receive(nowMs());
        b.tick(nowMs());
        Sleep(5);
    }
    check(b.gone.count(static_cast<uint16_t>(a.id)) == 1, "B is told A left");
    for (auto& [net, r] : b.remotes)
        printf("        B also sees %u '%s' model 0x%016llX, %zu poses\n", net, r.name.c_str(), (unsigned long long)r.model,
               r.samples.size());
    Writer bye(BYE);
    b.sendRaw(bye);
    printf(fails ? "wire_test: %d FAILED\n" : "wire_test: all ok\n", fails);
    return fails ? 1 : 0;
}
