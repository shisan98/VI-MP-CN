// Compare actual adapter dispatch with the release-pinned SDK, with a recording
// native boundary instead of a game. No entity creation, GPU or account.
#include "gamehost_ped_bridge.h"
#include "host/natives.h"
#include <array>
#include <cstdio>
#include <vector>

namespace {
struct Call {
    std::uint64_t id;
    std::vector<std::uint64_t> args;
    unsigned completes;
    bool operator==(const Call& b) const {
        return id == b.id && args == b.args && completes == b.completes;
    }
};
std::vector<Call> calls;
std::array<std::uint64_t, 2> result{};
int failures;
void expect(bool ok, const char* name) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", name); ++failures; }
}
}
void vimp::host::beginNative(std::uint64_t id) { calls.push_back({id, {}, 0}); }
void vimp::host::pushCell(std::uint64_t n) { calls.back().args.push_back(n); }
std::uint64_t* vimp::host::runNative() { ++calls.back().completes; return result.data(); }

int main() {
    using pedread::State;
    struct Check { State state; BOOL (*original)(Ped); };
    const Check checks[] = {
        {State::ragdoll, PED::IS_PED_RAGDOLL}, {State::jumping, PED::IS_PED_JUMPING},
        {State::falling, PED::IS_PED_FALLING}, {State::climbing, PED::IS_PED_CLIMBING},
        {State::vaulting, PED::IS_PED_VAULTING}, {State::climbing_ladder, PED::_IS_PED_CLIMBING_LADDER},
        {State::swimming, PED::IS_PED_SWIMMING}, {State::swimming_underwater, PED::IS_PED_SWIMMING_UNDER_WATER},
        {State::ducking, PED::IS_PED_DUCKING}, {State::shooting, PED::IS_PED_SHOOTING},
        {State::in_melee, PED::IS_PED_IN_MELEE_COMBAT}, {State::being_grappled, PED::GET_PED_IS_BEING_GRAPPLED},
        {State::entering_vehicle, PED::IS_PED_GETTING_INTO_A_VEHICLE},
        {State::in_any_vehicle, [](Ped p) { return PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE); }}
    };
    const Ped high{0xF123456789ABCDEFull, 0xC001002003004005ull};
    const Vehicle vehicle{0x8ABCDEF012345678ull, 0x9ABCDEF0FEDCBA98ull};
    const std::array<Ped, 4> refs{{high, {0, high.b}, {high.a, 0}, {0, 0}}};
    auto parity = [](auto legacy, auto host, const char* label) {
        calls.clear();
        const auto want = legacy();
        const auto trace = calls;
        calls.clear();
        const auto have = host();
        expect(have == want && calls == trace && calls.size() == 1 && calls.front().completes == 1, label);
    };
    for (auto p : refs) {
        for (auto raw : {0u, 1u, 0xFFFFFFF9u}) {
            result = {raw, 0};
            for (auto check : checks)
                parity([&] { return check.original(p); }, [&] { return pedread::read(p, check.state); }, "ped predicate");
            parity([&] { return PED::IS_PED_IN_VEHICLE(p, vehicle, FALSE, FALSE, FALSE); },
                   [&] { return pedread::in_vehicle(p, vehicle); }, "two references and exact vehicle flags");
            parity(PLAYER::GET_PLAYER_INDEX, ::vimp::gamehost::ped::local_player_index, "signed player index");
        }
        result = {p.a, p.b};
        parity(PLAYER::PLAYER_PED_ID, pedread::local_ped, "both player ped cells");
    }
    calls.clear();
    expect(pedread::read(high, static_cast<State>(-1)) == 0 && calls.empty(), "unknown state makes no call");
    return failures != 0;
}
