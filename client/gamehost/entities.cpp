#include "entities.h"
#include "../host/natives.h"

namespace vimp::gamehost {
namespace {
Entity sdk_entity(EntityRef ref) { return {ref.first, ref.second}; }
}

std::int32_t entity_exists(EntityRef ref) {
    return ENTITY::DOES_ENTITY_EXIST(sdk_entity(ref));
}
EntityCoordinates entity_coordinates(EntityRef ref, std::int32_t alive) {
    const Vector3 p = ENTITY::GET_ENTITY_COORDS(sdk_entity(ref), alive);
    return {p.x, p.y, p.z, p._w};
}
float entity_heading(EntityRef ref) { return ENTITY::GET_ENTITY_HEADING(sdk_entity(ref)); }
float entity_speed(EntityRef ref) { return ENTITY::GET_ENTITY_SPEED(sdk_entity(ref)); }
std::int32_t entity_attached_to(EntityRef ref, EntityRef holder) {
    return ENTITY::IS_ENTITY_ATTACHED_TO_ENTITY(sdk_entity(ref), sdk_entity(holder));
}
void attach_entity(EntityRef ref, EntityRef holder, const AttachPlace& p) {
    const auto vec = [](const float (&v)[3]) {
        Vector3 out{};
        out.x = v[0], out.y = v[1], out.z = v[2];
        return out;
    };
    const auto bit = [&](int i) { return p.bits >> i & 1 ? TRUE : FALSE; };
    ENTITY::ATTACH_ENTITY_TO_ENTITY(sdk_entity(ref), sdk_entity(holder), p.bone, vec(p.offset), vec(p.rotation), bit(0), bit(1),
                                    bit(2), bit(3), p.order);
}
void detach_entity(EntityRef ref) { ENTITY::DETACH_ENTITY(sdk_entity(ref), TRUE, TRUE); }

} // namespace vimp::gamehost
