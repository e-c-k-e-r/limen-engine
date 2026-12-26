-- the tool gun (items/toolgun.json), ticking only while in hand: +attack uses its tool on what the eye meets, +attack2 takes the next tool (shown with
-- its name in the HUD). remove: gone, the whole of it (a character's or a ragdoll's root, not the bone the ray met); freeze: frozen where it is, or let
-- go; weld and rope: the first click's and the second's held together, rigidly or by a rope as long as between them (the second may be the world);
-- unweld: its constraints gone; properties: its tabs in the context menu's window. What is the world (worldspawn, static props, the map's still parts
-- that are not doors or movers) it refuses, as Garry's Mod's does. Each use shows its tracer and a ring where it met, and sounds as Garry's Mod's
local ent = ent
local reach = 64
local tools = { "remove", "freeze", "weld", "rope", "unweld", "properties" }
local tool = 1
local first = nil -- weld and rope: the first click's { uid, at }
local was = { attack = false, attack2 = false }
-- its pictures: Garry's Mod's where it is mounted, else Half-Life 2's
local function picture( gmod, hl2 ) return vfs.exists( gmod ) and gmod or hl2 end
local looks = {
	tracer = picture( "valve://materials/effects/tool_tracer.vmt", "valve://materials/sprites/laserbeam.vmt" ),
	ring = picture( "valve://materials/effects/select_ring.vmt", "valve://materials/sprites/glow04_noz.vmt" ),
	flash = "valve://materials/sprites/glow04_noz.vmt",
}

local function uiSound( holder, key )
	holder:callHook( "sound:Emit.%UID%", { filename = string.resolveURI( "/ui/" .. key .. ".ogg" ), spatial = true, streamed = true, volume = "sfx", loop = false }, 0 )
end
-- its name with its tool, and the HUD told
local function named( holder )
	ent:setProperty( "item.name", "Tool Gun: " .. tools[tool] )
	if holder then holder:callHook( "inventory:Changed.%UID%", { holder = holder:uid(), item = ent:uid(), held = inventory.heldIndex( holder ) - 1 } ) end
end
-- the world: its own parts, a static prop, the map's still things that do not move or act (doors, movers and rotators do)
local function isWorld( prop )
	if string.matched( prop:name(), "/^worldspawn/" ) or prop:property( "gi.static" ) then return true end
	if prop:property( "physics.category" ) ~= "static" then return false end
	return prop:property( "mover.mode" ) == nil and prop:property( "rotator.speed" ) == nil and prop:property( "follower.mode" ) == nil -- (doors, movers, rotators act)
end
-- what the eye meets: the entity (nil: nothing), where, and whether it is the world
local function aimed( holder, eye )
	local forward = eye:axes().forward
	local prop, depth = holder:getComponent( "PhysicsBody" ):rayCast( eye.position, forward * reach )
	if not depth or depth < 0 or not prop or prop:uid() == holder:uid() then return nil, eye.position + forward * reach, false end
	return prop, eye.position + forward * depth, isWorld( prop )
end
-- where its shots leave it: its view's muzzle, else just ahead of the eye, low and to the right as its model is
local function muzzle( eye )
	local at = inventory.muzzle( ent )
	if at then return at end
	local axes = eye:axes()
	return eye.position + axes.forward * 0.4 + axes.right * 0.12 - axes.up * 0.1
end
ent:addHook( "item:Equip.%UID%", function( payload ) named( entities.get( payload.holder ) ) end )
named( nil )

local use = {
	remove = function( holder, prop, at, world )
		if world then return false end
		local whole = entities.whole( prop )
		if whole:uid() == holder:uid() or whole:hasComponent( "Camera" ) then return false end -- (not a player)
		effect.add( looks.flash, whole:getComponent( "Transform" ):flatten().position, 1.2, 0.25, "additive" )
		entities.destroy( whole )
		return true
	end,
	freeze = function( holder, prop, at, world )
		if world or not prop:hasComponent( "PhysicsBody" ) then return false end
		local physics = prop:getComponent( "PhysicsBody" )
		if physics:frozen() then physics:freeze( false ) elseif physics:getMass() > 0 then physics:freeze( true ) else return false end
		return true
	end,
	weld = function( holder, prop, at, world ) return "pair" end,
	rope = function( holder, prop, at, world ) return "pair" end,
	unweld = function( holder, prop, at, world )
		if world or not prop:hasComponent( "PhysicsBody" ) then return false end
		prop:getComponent( "PhysicsBody" ):unconstrain()
		return true
	end,
	properties = function( holder, prop, at, world ) return not world and editor.inspect( entities.whole( prop ) ) end,
}
-- weld and rope: the first click remembered, the second joins them
local function pair( holder, prop, at )
	if not prop:hasComponent( "PhysicsBody" ) then return false end
	if not first then first = { uid = prop:uid(), at = at } return true end
	local a = entities.get( first.uid )
	local from = first.at
	first = nil
	if not a or a:uid() == prop:uid() then return false end
	local constraint = a:getComponent( "PhysicsBody" ):constrain( prop:getComponent( "PhysicsBody" ) )
	if tools[tool] == "weld" then constraint:constrainWeld( at, Vector3f( 0, 1, 0 ) ) else constraint:constrainDistance( from, at, true ) end
	return true
end

ent:bind( "tick", function( self )
	local holder = inventory.holder( ent )
	if not holder or inventory.held( holder ) ~= ent then return end
	local attack, attack2 = inputs.action( "attack" ), inputs.action( "attack2" )
	local pressed, pressed2 = attack and not was.attack, attack2 and not was.attack2
	was.attack, was.attack2 = attack, attack2
	local control = holder:getComponent( "PlayerInputBehavior::State" )
	if not control or not control.control then return end
	if pressed2 then
		tool = tool % #tools + 1
		first = nil
		named( holder )
		uiSound( holder, "select" )
		return
	end
	if not pressed then return end
	local eye = holder:getComponent( "Camera" ).transform:flatten()
	local prop, at, world = aimed( holder, eye )
	-- the shot, whatever it does: its tracer to where it met, a ring there, its sound and its view's fire
	effect.streak( muzzle( eye ), at, looks.tracer, 0.04, 0.12 )
	if prop then effect.add( looks.ring, at, 0.35, 0.3, "alpha" ) end -- (its ring is its picture's alpha)
	holder:playSound( "script:Airboat.FireGunRevDown", { spatial = false } )
	inventory.animate( ent, "fire" )
	local done = false
	if prop then
		done = use[tools[tool]]( holder, prop, at, world )
		if done == "pair" then done = pair( holder, prop, at ) end
	end
	if not done then uiSound( holder, "deny" ) end
end )
