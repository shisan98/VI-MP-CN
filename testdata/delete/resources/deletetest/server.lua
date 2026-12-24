-- What bot/src/deletetest.rs expects: at most 3 vehicles a player, and /wipe takes a player's away.
local function vehiclesOf(player)
    local mine = {}
    for _, vehicle in ipairs(GetAllVehicles()) do
        if NetworkGetEntityOwner(vehicle) == player then mine[#mine + 1] = vehicle end
    end
    return mine
end

AddEventHandler('entityCreated', function(entity, owner, kind)
    if kind ~= 2 or #vehiclesOf(owner) <= 3 then return end
    print(('vehicle %d of player %d is one too many: %s, there now: %s'):format(entity, owner, DeleteEntity(entity), DoesEntityExist(entity)))
end)
RegisterCommand('wipe', function(source)
    for _, vehicle in ipairs(vehiclesOf(source)) do DeleteVehicle(vehicle) end
    print(('player %d itself: %s'):format(source, DeleteEntity(source)))
end, false)
