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
-- what is in hand shows its own crosshair in pieces (item.crosshair), else the HUD's: a portal gun's piece as its portal may or may not go where it aims
local crosshair = ent:panel( "crosshair" )
local root = ent:panel( "hud" )
local reticle = { held = nil, uid = 0, pieces = {}, next = 0 }
local function pieces( held )
	local uid = held and held:uid() or 0
	if uid == reticle.uid then return end
	for _, piece in ipairs( reticle.pieces ) do piece.panel:remove() end
	reticle.pieces = {}
	reticle.held = held
	reticle.uid = uid
	-- (the HUD's own stays in the middle unless a piece takes its place: one tied to no portal)
	local parts = held and held:property( "item.crosshair" ) or nil
	local replaced = false
	for _, part in ipairs( parts or {} ) do if ( part.portal or 0 ) == 0 then replaced = true end end
	crosshair:set( "visible", not replaced )
	if not parts then return end
	for _, part in ipairs( parts ) do
		local at = part.at or { 0, 0 }
		local text = part.text and part.text ~= ""
		local image = part.image and part.image ~= ""
		-- (one with neither is only there to take the HUD's own away)
		if text or image then
			-- (its size in the Gui's pixels: as big as the Gui)
			local size = part.size or 32
			local definition = { kind = text and "label" or "image", align = "center", pivot = { 0.5 - at[1], 0.5 + at[2] }, height = size, width = size * ( part.aspect or 1 ),
				color = part.color or { 1, 1, 1, 1 }, control = true, mouse = false }
			if text then definition.text = part.text definition.font = part.font definition.textAlign = "center" definition.textColor = part.color definition.textSize = size definition.sharp = true
			else definition.image = part.image .. ( part.additive and "#additive" or "" ) definition.uv = part.uv end
			table.insert( reticle.pieces, { panel = root:add( definition ), portal = part.portal or 0, when = part.when or 0, alone = part.alone or false } )
		end
	end
end
-- a portal gun's pieces shown as its portals may be put where it aims, looked at ten times a second, one portal's in turn (a fit that finds
-- nothing tries a thousand places: both in one tick were a 30 ms frame)
local function aimed()
	local held = reticle.held
	if not held or #reticle.pieces == 0 or time.current() < reticle.next then return end
	reticle.next = time.current() + 0.05
	reticle.turn = 3 - ( reticle.turn or 2 )
	local may, fires = {}, { weapon.portal( held, 1 ), weapon.portal( held, 2 ) }
	for _, piece in ipairs( reticle.pieces ) do
		if piece.portal == reticle.turn then
			-- (one of a portal it does not fire, or one shown alone while it fires both: hidden)
			local shown = fires[piece.portal] and not ( piece.alone and fires[3 - piece.portal] )
			if shown and piece.when > 0 then
				if may[piece.portal] == nil then may[piece.portal] = weapon.placeable( held, piece.portal ) end
				shown = ( piece.when == 1 ) == may[piece.portal]
			end
			piece.panel:set( "visible", shown )
		end
	end
end
local function show()
	local held = inventory.held( player )
	pieces( held )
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
	-- (what is in hand, as it changes however it does: a gun carried through a level change comes in with no change told)
	local held = inventory.held( player )
	if ( held and held:uid() or 0 ) ~= reticle.uid then show() end
	aimed()
	local h, a = player:property( "health.health" ), player:property( "health.armor" )
	if h and h ~= shown.health then shown.health = h health:set( "text", "Health " .. math.ceil( h ) ) end
	if a and a ~= shown.armor then shown.armor = a armor:set( "text", a > 0 and ( "Armor " .. math.ceil( a ) ) or "" ) end
end )
