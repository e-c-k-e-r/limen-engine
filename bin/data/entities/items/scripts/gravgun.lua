-- the gravity gun (items/gravgun.json), ticking only while in hand: +attack2 pulls a prop toward the eye and catches a holdable one near enough into the holder's hands
-- (scripts/player.lua's, the `player:Carry` hook); +attack launches what the hands carry (`player:Throw`), or punts what is just in front
local ent = ent
local reach = { pull = 24, punt = 4 }
local timers = { fire = Timer.new(), heavy = Timer.new() }
timers.fire:start()
timers.heavy:start()

local function sound( holder, key )
	holder:callHook( "sound:Emit.%UID%", { filename = string.resolveURI( "/ui/" .. key .. ".ogg" ), spatial = true, streamed = true, volume = "sfx", loop = false }, 0 )
end
-- what the eye's ray meets within `distance` that is not the world, and how far it is
local function aimed( holder, eye, distance )
	local prop, depth = holder:getComponent( "PhysicsBody" ):rayCast( eye.position, eye:axes().forward * distance )
	if depth >= 0 and prop and not string.matched( prop:name(), "/^worldspawn/" ) then return prop end
	return nil
end

ent:bind( "tick", function( self )
	local holder = inventory.holder( ent )
	if not holder or inventory.held( holder ) ~= ent then return end
	local control = holder:getComponent( "PlayerInputBehavior::State" )
	if not control or not control.control then return end
	local eye = holder:getComponent( "Camera" ).transform:flatten()
	local forward = eye:axes().forward
	local carried = holder:property( "carry.uid" ) or 0

	if inputs.action( "attack" ) then
		if timers.fire:elapsed() <= 0.5 then return end
		timers.fire:reset()
		if carried ~= 0 then holder:callHook( "player:Throw.%UID%", { force = 50 } ) inventory.animate( ent, "fire" ) return end
		local prop = aimed( holder, eye, reach.punt )
		if not prop then return end
		local physics = prop:getComponent( "PhysicsBody" )
		physics:applyImpulse( forward * physics:getMass() * 20 )
		sound( holder, "phys_launch" .. math.random( 1, 4 ) )
		inventory.animate( ent, "fire" )
	elseif carried == 0 and inputs.action( "attack2" ) then
		local prop = aimed( holder, eye, reach.pull )
		if not prop then return end
		local physics = prop:getComponent( "PhysicsBody" )
		local distanceSquared = ( prop:getComponent( "Transform" ).position - eye.position ):magnitude()
		local catch = holder:property( "use.length" ) or 2.5 -- (a pulled prop this near is held, as one used is: HL2's gravity gun catches what it pulls)
		if prop:property( "holdable" ) and distanceSquared <= catch * catch then
			holder:callHook( "player:Carry.%UID%", { uid = prop:uid() } )
			sound( holder, "select" )
			inventory.animate( ent, "fire2" )
		else
			-- (pulled on, it went faster the nearer it came, past the player and away)
			physics:applyImpulse( forward * -physics:getMass() * 500 / distanceSquared )
			if timers.heavy:elapsed() > 1.0 then
				timers.heavy:reset()
				sound( holder, "phys_tooHeavy" )
			end
		end
	end
end )
