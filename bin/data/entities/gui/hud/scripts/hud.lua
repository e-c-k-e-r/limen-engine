-- the HUD (hud.json): the item in the player's hand, by its name and count, and a weapon's rounds (its clip / what the player carries, its second's), as
-- the player's inventory changes (a shot, a reload, ammo taken); its health and armour as they change
local ent = ent
local player = ent:getParent()
local item = ent:panel( "item" )
local ammo = ent:panel( "ammo" )
local health = ent:panel( "health" )
local armor = ent:panel( "armor" )
local shown = { health = nil, armor = nil }

-- a trigger's rounds: "clip / carried", "carried" without a clip, "" when it needs none
local function rounds( held, which )
	local clip, carried = weapon.clip( held, which ), weapon.ammo( held, which )
	if clip >= 0 then return clip .. " / " .. carried end
	return carried > 0 and tostring( carried ) or ""
end
local function show()
	local held = inventory.held( player )
	item:set( "text", held and inventory.name( held ) or "" )
	local text = ""
	if held and weapon.is( held ) then
		text = rounds( held, 1 )
		local second = rounds( held, 2 )
		if second ~= "" then text = text .. "   " .. second end
	end
	ammo:set( "text", text )
end
player:addHook( "inventory:Changed.%UID%", function( payload ) show() end )
show()
ent:bind( "tick", function( self )
	local h, a = player:property( "health.health" ), player:property( "health.armor" )
	if h and h ~= shown.health then shown.health = h health:set( "text", "Health " .. math.ceil( h ) ) end
	if a and a ~= shown.armor then shown.armor = a armor:set( "text", a > 0 and ( "Armor " .. math.ceil( a ) ) or "" ) end
end )
