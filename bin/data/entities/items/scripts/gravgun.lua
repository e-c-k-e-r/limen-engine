-- the gravity gun (items/gravgun.json), ticking only while in hand, as Half-Life 2's (game/server/hl2/weapon_physcannon.cpp; its numbers in Source units
-- noted, metres here): +attack2 takes hold of what moves within 6.35 m of the eye (250 u), and pulls what is farther, to 25.4 m (1000 u), toward the eye in
-- pulses; what it holds floats before the eye as the eye turns, until +attack2 drops it or +attack launches it; +attack with nothing held punts what is
-- within 6.35 m. Too heavy (over 250 kg), the world, flesh (a character, a ragdoll): it will not. What the hands carry (+use, player.lua) +attack throws
local ent = ent
local spec = ent:properties( "tool", {
	holding = { false, "it holds something (the player's +use is not its: player.lua's hands are left alone)" },
} )
local UNIT = 0.0254
local reach = { hold = 250 * UNIT, pull = 1000 * UNIT, punt = 250 * UNIT }
local maxMass = 250
local timers = { primary = 0, secondary = 0, pulse = 0 }
local held = { uid = 0, mass = 0, turn = nil, facing = nil, upright = false, inside = nil, error = 0, since = 0 }
local was = { attack = false, attack2 = false }
local heavyLatch = false
local looks = {
	core = "valve://materials/sprites/orangecore1.vmt",
	blast = "valve://materials/sprites/orangecore2.vmt",
	beam = "valve://materials/sprites/orangelight1.vmt",
	flare = "valve://materials/sprites/orangeflare1.vmt",
}
local S = "valve://sound/weapons/physcannon/"
local sounds = {
	launch = { S .. "superphys_launch1.wav", S .. "superphys_launch2.wav", S .. "superphys_launch4.wav" },
	dryfire = S .. "physcannon_dryfire.wav", pickup = S .. "physcannon_pickup.wav", drop = S .. "physcannon_drop.wav",
	heavy = S .. "physcannon_tooheavy.wav", hold = S .. "hold_loop.wav",
}

local function play( holder, file, volume, pitch, loop ) return holder:playSound( file, { spatial = false, volume = volume, pitch = pitch, loop = loop or false, unique = loop or false } ) end
local function now() return time.current() end
-- what it may take hold of (and pull): moves, not flesh, not over 250 kg; and what it may punt: moves, not flesh
local function moves( prop )
	if not prop or not prop:hasComponent( "PhysicsBody" ) or string.matched( prop:name(), "/^worldspawn/" ) then return false end
	local physics = prop:getComponent( "PhysicsBody" )
	return physics:getMass() > 0 and not physics:frozen()
end
local function flesh( prop ) local whole = entities.whole( prop ) return whole:uid() ~= prop:uid() or whole:property( "graph.renderer.skinned" ) == true or whole:property( "graph.physics.ragdoll" ) == true end -- (a character, a ragdoll)
local function carriable( prop ) return moves( prop ) and not flesh( prop ) and prop:getComponent( "PhysicsBody" ):getMass() <= maxMass end
-- what the eye's ray meets within `distance` (not the holder), and how far
-- what it aims at, through the portals the aim goes through; how far, where it met it, and which way the aim went on out of the last (nil, -1: nothing)
local function aimed( holder, eye, distance )
	local prop, depth, at, way = holder:getComponent( "PhysicsBody" ):rayCastThrough( eye.position, eye:axes().forward * distance )
	if not depth or depth < 0 or not prop or prop:uid() == holder:uid() then return nil, -1 end
	return prop, depth, at, way
end
local function muzzle( eye )
	local at = inventory.muzzle( ent )
	if at then return at end
	local axes = eye:axes()
	return eye.position + axes.forward * 0.45 + axes.right * 0.14 - axes.up * 0.12
end
-- a glow at its muzzle: on its view as it is drawn (its size as the view's lens shows it), else where `at` is
local function glow( image, at, size, seconds )
	if not effect.view( image, ent, size, seconds, "additive" ) then effect.add( image, at, size, seconds, "additive" ) end
end
local function centreOf( physics ) local b = physics:bounds() return ( b.min + b.max ) * 0.5, ( b.max - b.min ) * 0.5 end
local function facingOf( eye ) local forward = eye:axes().forward return Quaternion.axisAngle( Vector3f( 0, 1, 0 ), math.atan2( forward.x, forward.z ) ) end
-- the launch's look: a beam from what went to the gun, its core flaring
local function blast( eye, at )
	local from = muzzle( eye )
	if at then effect.streak( from, at, looks.beam, 0.25, 0.1 ) end
	glow( looks.blast, from, 0.12, 0.1 )
end

-- let go of what it holds: its mass back, gravity on; `launch` a speed along the eye (and a spin), else its speed kept as it was but no more than 7.24 m/s
local function release( holder, eye, launch )
	local prop = held.uid ~= 0 and entities.get( held.uid ) or nil
	local mass = held.mass
	held.uid = 0
	spec.holding = false
	if holder then holder:stopSound( sounds.hold ) end
	if not prop or not prop:hasComponent( "PhysicsBody" ) then return end
	local physics = prop:getComponent( "PhysicsBody" )
	physics:stopDriving()
	physics:setMass( mass )
	physics:enableGravity( true )
	prop:fire( launch and "OnPhysGunPunt" or "OnPhysGunDrop", nil, holder and holder:uid() or 0 )
	if launch and eye then
		-- player_pickup.cpp: 1500 u/s to 100 kg, falling on a spline to 700 u/s at 600 kg; a random spin of up to 600 degrees a second each way
		local speed = 1500
		if mass > 100 then local t = math.min( 1, ( math.min( mass, 1000 ) - 100 ) / 500 ) speed = 1500 + ( 700 - 1500 ) * ( 3 * t * t - 2 * t * t * t ) end
		physics:setVelocity( eye:axes().forward * ( speed * UNIT ) )
		local spin = Vector3f( math.random() * 2 - 1, math.random() * 2 - 1, math.random() * 2 - 1 )
		local rate = spin:norm() * math.rad( 600 )
		if rate > 0 then physics:setAngularVelocity( Quaternion.axisAngle( spin:normalize(), rate * 0.1 ), 0.1 ) end
	else
		local velocity = physics:getVelocity()
		local speed = velocity:norm()
		if speed > 285 * UNIT then physics:setVelocity( velocity * ( 285 * UNIT / speed ) ) end
	end
end
ent:addHook( "item:Holster.%UID%", function( payload ) release( entities.get( payload.holder ), nil, false ) end )

-- take hold: it weighs a kilogram while held (it does not push the player about), floats, keeps how it is turned to the eye, or is carried as it
-- prefers (player.lua's: `carried.turn` to the facing, `carried.upright` a floor turret taken not upright)
local function takeHold( holder, eye, prop )
	local physics = prop:getComponent( "PhysicsBody" )
	held.uid = prop:uid()
	prop:fire( "OnPhysGunPickup", nil, holder and holder:uid() or 0 )
	held.mass = physics:getMass()
	local transform = prop:getComponent( "Transform" ):flatten()
	held.turn = eye.orientation:inverse():multiply( transform.orientation )
	local facing = prop:property( "carried.turn" )
	held.facing = type( facing ) == "table" and facing[1] and Quaternion( facing[1], facing[2], facing[3], facing[4] ) or nil
	held.upright = not held.facing and prop:property( "carried.upright" ) == true and transform.orientation:rotate( Vector3f( 0, 1, 0 ) ).y <= 0.9
	held.inside = transform.orientation:inverse():rotate( centreOf( physics ) - transform.position ) -- (its centre in its own axes, as it was taken)
	held.error, held.since = 0, now()
	spec.holding = true
	physics:setMass( 1 )
	physics:enableGravity( false )
	play( holder, sounds.pickup, 0.22 )
	play( holder, sounds.hold, 0.32, 1.0, true )
	inventory.animate( ent, "fire", "hold" )
end

-- where it holds what it holds: before the eye (its pitch kept within 75 degrees), as far as the player's reach (0.575 m, its box's half diagonal)
-- and what it holds sticks out toward it, plus 0.61 m (24 u); half of that much nearer when a wall is closer than that
local function holdPoint( holder, eye, physics )
	local axes = eye:axes()
	local forward = axes.forward
	local limit = math.sin( math.rad( 75 ) )
	if math.abs( forward.y ) > limit then
		local flat = Vector3f( forward.x, 0, forward.z ):normalize()
		local y = forward.y > 0 and limit or -limit
		forward = flat * math.sqrt( 1 - y * y ) + Vector3f( 0, y, 0 )
	end
	local _, half = centreOf( physics )
	local r = 22.6 * UNIT + math.abs( forward.x ) * half.x + math.abs( forward.y ) * half.y + math.abs( forward.z ) * half.z
	local distance = 24 * UNIT + r
	local _, wall = holder:getComponent( "PhysicsBody" ):rayCast( eye.position, forward * ( 12 * UNIT + r ), 1 ) -- (the still world's only)
	if wall and wall >= 0 then distance = 0.5 * r end
	local point = eye.position + forward * distance
	-- not within its reach of the player's middle, across
	local middle = holder:getComponent( "Transform" ):flatten().position
	local across = Vector3f( point.x - middle.x, 0, point.z - middle.z )
	local far = across:norm()
	if far < r and far > 0 then point = point + across * ( ( r - far ) / far ) end
	return point
end

ent:bind( "tick", function( self )
	local holder = inventory.holder( ent )
	if not holder or inventory.held( holder ) ~= ent then return end
	local control = holder:getComponent( "PlayerInputBehavior::State" )
	if not control or not control.control then release( holder, nil, false ) return end
	local attack, attack2 = inputs.action( "attack" ), inputs.action( "attack2" )
	local pressed, pressed2 = attack and not was.attack, attack2 and not was.attack2
	was.attack, was.attack2 = attack, attack2
	if not attack2 then heavyLatch = false end
	local eye = holder:getComponent( "Camera" ).transform:flatten()
	local forward = eye:axes().forward
	local t = now()

	-- what the hands carry (+use): +attack throws it, as player.lua's hands do
	local carried = holder:property( "carry.uid" ) or 0
	if carried ~= 0 and held.uid == 0 then
		if pressed and t >= timers.primary then timers.primary = t + 0.5 holder:callHook( "player:Throw.%UID%", { force = 50 } ) inventory.animate( ent, "fire2" ) end
		return
	end

	if held.uid ~= 0 then
		local prop = entities.get( held.uid )
		if not prop then release( holder, nil, false ) return end
		if pressed and t >= timers.primary then
			timers.primary, timers.secondary = t + 0.5, t + 0.5
			local at = centreOf( prop:getComponent( "PhysicsBody" ) )
			release( holder, eye, true )
			blast( eye, at )
			play( holder, sounds.launch[math.random( 1, #sounds.launch )], 0.27, 1.1 + math.random() * 0.1 )
			inventory.animate( ent, "fire2" )
			return
		end
		if pressed2 and t >= timers.secondary then
			timers.primary, timers.secondary = t + 0.5, t + 0.5
			release( holder, eye, false )
			play( holder, sounds.drop, 0.22 )
			inventory.animate( ent, "fire" )
			return
		end
		-- floated to its place by each physics step (the shadow controller's arrival in one), no faster than 25.4 m/s (1000 u/s) nor 3600 degrees a
		-- second, turned as the eye is: its centre where the hold puts it
		local physics = prop:getComponent( "PhysicsBody" )
		if physics:frozen() then release( holder, nil, false ) return end
		local centre = centreOf( physics )
		local target = holdPoint( holder, eye, physics )
		local want = eye.orientation:multiply( held.turn )
		if held.upright then want = forward.y >= 0 and eye.orientation or facingOf( eye ) elseif held.facing then want = facingOf( eye ):multiply( held.facing ) end
		local origin
		origin, want = physics:heldThrough( eye.position, target - want:rotate( held.inside ), want, holder:getComponent( "PhysicsBody" ) ) -- (gone through a portal the eye looks through, or across one either went through: held past it)
		physics:driveTo( origin, want, 0, 1000 * UNIT, math.rad( 3600 ) )
		local dt = math.max( time.delta(), 1 / 240 )
		-- held back too long (a wall, something heavy) it is let go: after a second, its distance from its place (past a portal, there) filtered over
		-- time past 0.305 m (12 u)
		if t - held.since > 1 then
			held.error = ( 1 - dt ) * held.error + dt * ( origin + want:rotate( held.inside ) - centre ):norm()
			if held.error > 12 * UNIT then release( holder, nil, false ) play( holder, sounds.drop, 0.22 ) inventory.animate( ent, "fire" ) return end
		end
		glow( looks.core, muzzle( eye ), 0.05 + math.random() * 0.01, 0 )
		glow( looks.flare, muzzle( eye ), 0.03 + math.random() * 0.01, 0 )
		return
	end

	-- punt: what moves within 6.35 m, its aim lifted when it points down: Source's PuntVPhysics, 15000 at its middle and its mass (to 250 kg) times
	-- 600 where it was hit (so what is held to a hinge turns: a carousel), kg in/s; else a dry fire
	if pressed and t >= timers.primary then
		timers.primary, timers.secondary = t + 0.5, t + 0.5
		local prop, depth, at, aim = aimed( holder, eye, reach.punt )
		if not prop or not moves( prop ) or flesh( prop ) then
			play( holder, sounds.dryfire, 0.22 )
			inventory.animate( ent, "fire" )
			return
		end
		local physics = prop:getComponent( "PhysicsBody" )
		local mass = math.min( physics:getMass(), maxMass )
		local way = Vector3f( aim.x, aim.y, aim.z ) -- (the aim's way as it met it: past a portal, its way out of it)
		if way.y < 0 then way = Vector3f( way.x, way.y * -0.65, way.z ):normalize() end
		physics:applyImpulse( way * ( 15000 * UNIT ) )
		physics:applyImpulseAtPoint( way * ( mass * 600 * UNIT ), at )
		prop:fire( "OnPhysGunPunt", nil, holder:uid() )
		blast( eye, eye.position + forward * depth )
		play( holder, sounds.launch[math.random( 1, #sounds.launch )], 0.27, 1.1 + math.random() * 0.1 )
		inventory.animate( ent, "fire2" )
		return
	end

	-- +attack2: take hold of what is near, pull what is farther in pulses ten a second (101.6 kg·m/s toward the eye, less below 50 kg), or too heavy
	if attack2 and t >= timers.secondary and t >= timers.pulse then
		timers.pulse = t + 0.1
		local prop, depth, at, aim = aimed( holder, eye, reach.pull )
		if prop and carriable( prop ) then
			if depth <= reach.hold then
				timers.secondary = t + 0.5
				takeHold( holder, eye, prop )
				return
			end
			local physics = prop:getComponent( "PhysicsBody" )
			local mass = physics:getMass()
			local push = 4000 * UNIT
			if mass < 50 then push = push * ( mass + 0.5 ) / 50 end
			-- (back along the aim: past a portal, toward the one it came out of)
			physics:applyImpulse( Vector3f( -aim.x, -aim.y, -aim.z ) * push )
			glow( looks.core, muzzle( eye ), 0.045, 0.1 )
		elseif not heavyLatch then
			heavyLatch = true
			play( holder, sounds.heavy, 0.4 )
		end
	end
	-- ready: something it may take hold of is before it, its core glows
	local prop, depth = aimed( holder, eye, reach.hold )
	if prop and carriable( prop ) then glow( looks.core, muzzle( eye ), 0.03 + math.random() * 0.008, 0 ) end
end )
