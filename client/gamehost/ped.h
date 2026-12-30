#pragma once

#include "natives.h"

namespace vimp::gamehost::ped {

// Script-thread observations, not network state. Read exactly the observation
// requested; do not probe all states, cache across frames, or suppress errors.
// Return the SDK's signed predicate value, including non-canonical true values.
enum class State {
    ragdoll, jumping, falling, climbing, vaulting, climbing_ladder,
    swimming, swimming_underwater, ducking, shooting, in_melee, being_grappled,
    entering_vehicle, in_any_vehicle
};
std::int32_t read(EntityRef ped, State state);
std::int32_t in_vehicle(EntityRef ped, EntityRef vehicle);
// The joaat of the context of the line the ped says now (JUMP, GENERIC_CURSE_MED...), 0 when it says nothing.
std::uint32_t speech_context(EntityRef ped);
// Whether that is one the game picked for it, not a mission's.
bool ambient_speech(EntityRef ped);
// Has it say a line of a context, in its own voice, as the game would; the context as `speech::unfinished` gives it.
// False: it does not (its voice has none, it is dead, it is saying that already).
bool say(EntityRef ped, std::uint32_t unfinished_context);
// Whom it fights, as the game has it; {0, 0}: nobody.
EntityRef current_target(EntityRef ped);
EntityRef local_ped();
std::int32_t local_player_index();
// A copy in a vehicle stays there: it is not knocked off a bike, and does not get out of a vehicle that no longer drives.
void stay_seated(EntityRef ped);
// Whether it is getting out of that vehicle.
bool getting_out(EntityRef ped, EntityRef vehicle);
// Sweat on its skin and clothes, 0 to 1.
float sweat(EntityRef ped);
void set_sweat(EntityRef ped, float amount);
// How rested it is, and the most it can be (0 when the game keeps none for it); `rest` gives it all of it back.
float stamina(EntityRef ped);
void set_running(EntityRef ped, bool sprint);  // into the running motion in this frame; its order stays
float most_stamina(EntityRef ped);
void rest(EntityRef ped);

// Our own player, as a server script asks (playerorders.h). `place` takes the point as SET_ENTITY_COORDS does.
void place(EntityRef ped, float x, float y, float z);
void turn(EntityRef ped, float heading);
void hold(EntityRef ped, bool still);
void ask_ground(float x, float y, float z);
// The wanted level. `raise_stars` only raises it (its crime is reported like one of the game's own, game+0x2367480);
// `clear_stars` takes effect a moment later.
std::int32_t stars(EntityRef ped);
void raise_stars(EntityRef ped, std::int32_t level);
void clear_stars(EntityRef ped);

} // namespace vimp::gamehost::ped
