-- the tool gun (items/toolgun.json), ticking only while in hand: +attack uses its tool on what the eye meets, +attack2 takes the next tool (shown with
-- its name in the HUD). remove: gone; freeze: frozen where it is, or let go; weld and rope: the first click's and the second's held together, rigidly or by
-- a rope as long as between them (the second may be the world); unweld: its constraints gone; properties: its tabs in the context menu's window
local ent = ent
local reach = 64
local tools = { "remove", "freeze", "weld", "rope", "unweld", "properties" }
local tool = 1
local first = nil -- weld and rope: the first click's { uid, at }
local was = { attack = false, attack2 = false }

local function sound( holder, key )
	holder:callHook( "sound:Emit.%UID%", { filename = string.resolveURI( "/ui/" .. key .. ".ogg" ), spatial = true, streamed = true, volume = "sfx", loop = false }, 0 )
end
-- its name with its tool, and the HUD told
local function named( holder )
	ent:setProperty( "item.name", "Tool Gun: " .. tools[tool] )
	if holder then holder:callHook( "inventory:Changed.%UID%", { holder = holder:uid(), item = ent:uid(), held = inventory.heldIndex( holder ) - 1 } ) end
end
-- what the eye meets: the entity (nil the world) and where
local function aimed( holder, eye )
	local forward = eye:axes().forward
	local prop, depth = holder:getComponent( "PhysicsBody" ):rayCast( eye.position, forward * reach )
	if depth < 0 or not prop or prop:uid() == holder:uid() then return nil, nil end
	local world = string.matched( prop:name(), "/^worldspawn/" )
	return prop, eye.position + forward * depth, world
end
ent:addHook( "item:Equip.%UID%", function( payload ) named( entities.get( payload.holder ) ) end )
named( nil )

local use = {
	remove = function( holder, prop, at, world )
		if world then return false end
		entities.destroy( prop )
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
	properties = function( holder, prop, at, world ) return not world and editor.inspect( prop ) end,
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
		sound( holder, "select" )
		return
	end
	if not pressed then return end
	local eye = holder:getComponent( "Camera" ).transform:flatten()
	local prop, at, world = aimed( holder, eye )
	local done = false
	if prop then
		done = use[tools[tool]]( holder, prop, at, world )
		if done == "pair" then done = pair( holder, prop, at ) end
	end
	sound( holder, done and "select" or "deny" )
	if done then inventory.animate( ent, "fire" ) end
end )
