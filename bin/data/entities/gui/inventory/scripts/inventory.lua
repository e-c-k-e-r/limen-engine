-- the inventory: a press of +inventory (Tab) opens it, the next or Escape closes it (when the player has control). What the player holds, each by its
-- name, how many and its slot: a click takes one with a slot in hand, or uses one a use does something with (a hypo, a kit, a battery); a right click
-- drops it. Beside it what a container the eye meets within reach holds (a crate, a body): a click takes one, Take all takes them all
local ent = ent
local spec = ent:properties( "inventory", {
	reach = { 2.5, "how far from the eye a container's contents are shown, metres", min = 0 },
	open = { "", "heard as it opens, a sound (a game add-on's: System Shock 2's MFD)" },
	close = { "", "heard as it closes" },
} )
local player = ent:getParent()
local menu = ent:panel()
local carried, loot, lootItems, lootTitle, takeAll = ent:panel( "carried" ), ent:panel( "loot" ), ent:panel( "lootItems" ), ent:panel( "lootTitle" ), ent:panel( "takeAll" )
local shown, was = false, false
local container = nil -- the uid of what it shows the contents of, 0 none

-- what the eye meets within reach that holds things (not the player): the whole of it, a body's root
local function looked()
	local eye = player:getComponent( "Camera" ).transform:flatten()
	local prop, depth = player:getComponent( "PhysicsBody" ):rayCast( eye.position, eye:axes().forward * ( spec.reach or 2.5 ) )
	if not depth or depth < 0 or not prop then return nil end
	local whole = entities.whole( prop )
	if whole:uid() == player:uid() or #inventory.items( whole ) == 0 then return nil end
	return whole
end
-- its name (with how many, a stack's) and its slot's key
local function label( item )
	local slot = item:property( "item.slot" ) or 0
	return inventory.name( item ) .. ( slot > 0 and ( "  [" .. slot .. "]" ) or "" )
end
local function usable( item )
	return ( item:property( "item.use.heal" ) or 0 ) > 0 or item:property( "item.use.full" ) == true or ( item:property( "item.use.charge" ) or 0 ) > 0
end

local fill
local function list()
	for _, child in ipairs( carried:children() ) do child:remove() end
	local items = inventory.items( player )
	local held = inventory.held( player )
	for i = 1, #items do
		local item = items[i]
		local button = carried:add( { kind = "button", text = label( item ), tooltip = ( held == item ) and "in hand" or "" } )
		button:on( "click", function()
			if usable( item ) then inventory.use( player, item )
			elseif ( item:property( "item.slot" ) or 0 ) > 0 then inventory.select( player, i ) end
			fill()
		end )
		button:on( "context", function() inventory.drop( player, i ) fill() end )
	end
	-- a container's
	for _, child in ipairs( lootItems:children() ) do child:remove() end
	local other = container ~= 0 and entities.get( container ) or nil
	loot:set( "visible", other ~= nil )
	if not other then return end
	lootTitle:set( "text", inventory.name( other ) ~= "" and inventory.name( other ) or other:name() )
	local contents = inventory.items( other )
	for i = 1, #contents do
		local item = contents[i]
		local button = lootItems:add( { kind = "button", text = label( item ) } )
		button:on( "click", function() inventory.give( player, item ) fill() end )
	end
end
fill = function() list() end
takeAll:on( "click", function()
	local other = container ~= 0 and entities.get( container ) or nil
	if other then inventory.transfer( other, player ) end
	fill()
end )

local function open( on )
	if on == shown then return end
	shown = on
	local heard = on and spec.open or spec.close
	if heard and heard ~= "" then player:playSound( heard, { spatial = false } ) end
	if on then
		local other = looked()
		container = other and other:uid() or 0
		fill()
		menu:set( "alpha", 0 ); menu:animate( { alpha = 1 }, 0.12 )
	end
	menu:set( "visible", on )
end
menu:on( "back", function() open( false ) end )
ent:bind( "tick", function()
	local held = inputs.action( "inventory" )
	local pressed = held and not was
	was = held
	if not pressed then return end
	if shown then open( false ) return end
	local state = player:getComponent( "PlayerInputBehavior::State" )
	if state and state.control and not editor.editing() then open( true ) end
end )
