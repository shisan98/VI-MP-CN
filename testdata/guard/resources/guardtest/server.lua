-- What bot/src/guardtest.rs expects: explosions of type 4, burst tyres and props on other players are
-- cancelled; props on others' vehicles are not.
AddEventHandler('explosionEvent', function(sender, ev)
    print(('explosionEvent: player %d, type %d at %.1f %.1f %.1f'):format(sender, ev.explosionType, ev.posX, ev.posY, ev.posZ))
    if ev.explosionType == 4 then CancelEvent() end
end)
AddEventHandler('propAttachEvent', function(sender, ev)
    print(('propAttachEvent: player %d, prop %d %s on %d (type %d, of %d), bone %d'):format(sender, ev.propId, ev.model, ev.target, ev.targetType, ev.owner, ev.bone))
    if ev.targetType == 1 then CancelEvent() end
end)
AddEventHandler('vehicleDamageEvent', function(sender, ev)
    print(('vehicleDamageEvent: player %d, vehicle %d of %d, windows %d tyres %d'):format(sender, ev.hitGlobalId, ev.owner, ev.windows, ev.tyres))
    if ev.tyres ~= 0 then CancelEvent() end
end)
