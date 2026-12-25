-- the HUD (hud.json): the item in the player's hand, by its name and count, as the player's inventory changes
local ent = ent
local player = ent:getParent()
local item = ent:panel( "item" )

local function show()
	local held = inventory.held( player )
	item:set( "text", held and inventory.name( held ) or "" )
end
player:addHook( "inventory:Changed.%UID%", function( payload ) show() end )
show()
