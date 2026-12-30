-- the physics gun (items/physgun.json), ticking only while in hand, as Garry's Mod's: +attack held takes hold of what the eye meets that is not the world
-- (a frozen one too) by the point it met, and holds that point where it was along the eye, the thing turned as the eye turns; the wheel brings it nearer or
-- farther; +use held turns it with the mouse instead of the eye (the look is taken from the camera while it does). +attack2 while holding freezes it where
-- it is and lets go; +reload unfreezes what the eye meets. Its beam bends from the gun to the point it holds, glowing at both ends, and it hums while it holds
local ent = ent
local spec = ent:properties( "tool", {
	holding = { false, "it holds something (the player's +use is its while it does: player.lua leaves it alone)" },
} )
local reach = 100
local turnScale = 50 -- (the mouse's look in radians, as the camera takes it: window.mouse.sensitivity's default)
local grab = { uid = 0, distance = 0, offset = nil, turn = nil, wait = false } -- (wait: +attack let go of since it froze what it held, before it takes hold again)
local was = { attack = false, attack2 = false, reload = false }
local colour = Vector4f( 0.25, 0.75, 1.0, 1.0 )
local function picture( gmod, hl2 ) return vfs.exists( gmod ) and gmod or hl2 end
local looks = {
	beam = picture( "valve://materials/sprites/physbeama.vmt", "valve://materials/sprites/physbeam.vmt" ),
	glow = "valve://materials/sprites/physcannon_bluelight1b.vmt",
	flash = "valve://materials/sprites/glow04_noz.vmt",
}
local sounds = {
	grab = { "valve://sound/weapons/physcannon/superphys_small_zap1.wav", "valve://sound/weapons/physcannon/superphys_small_zap2.wav", "valve://sound/weapons/physcannon/superphys_small_zap3.wav", "valve://sound/weapons/physcannon/superphys_small_zap4.wav" },
	hold = "valve://sound/weapons/physcannon/superphys_hold_loop.wav",
	off = "valve://sound/weapons/physgun_off.wav",
}

local function play( holder, file, loop, volume ) return holder:playSound( file, { spatial = false, loop = loop or false, unique = loop or false, volume = volume } ) end
local function isWorld( prop )
	if string.matched( prop:name(), "/^worldspawn/" ) or prop:property( "gi.static" ) then return true end
	if not prop:hasComponent( "PhysicsBody" ) then return true end
	local physics = prop:getComponent( "PhysicsBody" )
	return physics:getMass() <= 0 and not physics:frozen() -- (what never moves; one it froze moves again)
end
-- what the eye meets that it may hold, and where
local function aimed( holder, eye )
	local forward = eye:axes().forward
	local prop, depth = holder:getComponent( "PhysicsBody" ):rayCast( eye.position, forward * reach )
	if not depth or depth < 0 or not prop or prop:uid() == holder:uid() then return nil, eye.position + forward * reach end
	local at = eye.position + forward * depth
	if isWorld( prop ) then return nil, at end
	return prop, at
end
local function muzzle( eye )
	local at = inventory.muzzle( ent )
	if at then return at end
	local axes = eye:axes()
	return eye.position + axes.forward * 0.45 + axes.right * 0.14 - axes.up * 0.12
end
-- its beam, from the gun along the eye and bending to `to` (where it holds what lags behind the aim): short streaks along the curve, drawn anew each tick
-- for that frame only (0 s: ones that outlived it fanned out behind the aim as it turned)
local function beam( eye, to, distance )
	local from = muzzle( eye )
	local bend = eye.position + eye:axes().forward * ( distance * 0.6 )
	local last = from
	local pieces = 10
	for i = 1, pieces do
		local t = i / pieces
		local a, b = from + ( bend - from ) * t, bend + ( to - bend ) * t
		local point = a + ( b - a ) * t
		effect.streak( last, point, looks.beam, 0.05, 0, colour )
		last = point
	end
	if not effect.view( looks.glow, ent, 0.12, 0, "additive" ) then effect.add( looks.glow, from, 0.12, 0, "additive" ) end -- (on its gun as its view is drawn)
	effect.add( looks.glow, to, 0.3, 0, "additive" )
end
-- what it holds let go of, falling again (frozen: where it is)
local function letGo( holder, freeze )
	local prop = grab.uid ~= 0 and entities.get( grab.uid ) or nil
	grab.uid = 0
	spec.holding = false
	if holder then
		holder:stopSound( sounds.hold )
		local input = holder:getComponent( "PlayerInputBehavior::State" )
		if input then input.lookTaken = false input.wheelTaken = false end
	end
	if not prop then return end
	local physics = prop:getComponent( "PhysicsBody" )
	physics:stopDriving()
	physics:enableGravity( true )
	if freeze then
		physics:freeze( true )
		effect.add( looks.flash, prop:getComponent( "Transform" ):flatten().position, 1.0, 0.2, "additive" )
	end
	if holder then play( holder, sounds.off, false, 0.6 ) end
end
ent:addHook( "item:Holster.%UID%", function( payload ) letGo( entities.get( payload.holder ), false ) end )

ent:bind( "tick", function( self )
	local holder = inventory.holder( ent )
	if not holder or inventory.held( holder ) ~= ent then letGo( holder, false ) return end
	local control = holder:getComponent( "PlayerInputBehavior::State" )
	local attack, attack2, reload = inputs.action( "attack" ), inputs.action( "attack2" ), inputs.action( "reload" )
	local pressed, pressed2, pressedReload = attack and not was.attack, attack2 and not was.attack2, reload and not was.reload
	was.attack, was.attack2, was.reload = attack, attack2, reload
	if not control or not control.control then letGo( holder, false ) return end
	local eye = holder:getComponent( "Camera" ).transform:flatten()
	local forward = eye:axes().forward

	if grab.uid == 0 then
		if pressedReload then
			local prop = aimed( holder, eye )
			if prop and prop:getComponent( "PhysicsBody" ):frozen() then
				prop:getComponent( "PhysicsBody" ):freeze( false )
				effect.add( looks.flash, prop:getComponent( "Transform" ):flatten().position, 1.0, 0.2, "additive" )
				play( holder, sounds.grab[math.random( 1, #sounds.grab )], false, 0.5 )
			end
		end
		if not attack then grab.wait = false return end
		if grab.wait then return end
		local prop, at = aimed( holder, eye )
		if not prop then beam( eye, at, ( at - eye.position ):norm() ) return end -- (held with nothing in it: its beam to where it points)
		local physics = prop:getComponent( "PhysicsBody" )
		if physics:frozen() then physics:freeze( false ) end
		local transform = prop:getComponent( "Transform" ):flatten()
		grab.uid = prop:uid()
		grab.distance = ( at - eye.position ):norm()
		grab.offset = transform.orientation:inverse():rotate( at - transform.position ) -- (the point it met, in its own axes)
		grab.turn = eye.orientation:inverse():multiply( transform.orientation )
		spec.holding = true
		control.wheelTaken = true -- (the wheel pushes and pulls what it holds, not the next weapon)
		physics:enableGravity( false )
		play( holder, sounds.grab[math.random( 1, #sounds.grab )], false, 0.5 )
		play( holder, sounds.hold, true, 0.25 )
		inventory.animate( ent, "fire" )
	end
	local prop = entities.get( grab.uid )
	if not prop or not attack then letGo( holder, false ) return end
	if pressed2 then letGo( holder, true ) grab.wait = true return end
	local wheel = inputs.analog( "MouseWheel" )
	if wheel ~= 0 then grab.distance = math.max( 0.5, grab.distance + wheel / 120 * ( 0.4 + grab.distance * 0.08 ) ) end
	-- +use held: the mouse turns it, about the world's up and the eye's right, the eye kept still
	local turning = control.use or inputs.action( "use" )
	control.lookTaken = turning
	if turning then
		local taken = control.taken
		if taken.x ~= 0 or taken.y ~= 0 then
			local spin = Quaternion.axisAngle( Vector3f( 0, 1, 0 ), taken.x * turnScale ):multiply( Quaternion.axisAngle( eye:axes().right, taken.y * turnScale ) )
			local now = eye.orientation:multiply( grab.turn )
			grab.turn = eye.orientation:inverse():multiply( spin:multiply( now ) )
		end
		control.taken = Vector2f( 0, 0 )
	end
	-- the point it met to where the eye holds it; it turned as the eye is, plus how it was turned. Driven there by each physics step, as Garry's Mod's
	-- shadow controller: in 0.05 s (a ragdoll's bone 0.1 s), at most 5000 u/s and 5000 degrees a second (physgun_timeToArrive, _maxSpeed, _maxAngular)
	local physics = prop:getComponent( "PhysicsBody" )
	local transform = prop:getComponent( "Transform" ):flatten()
	local want = eye.orientation:multiply( grab.turn )
	local hold = eye.position + forward * grab.distance
	local origin = hold - want:rotate( grab.offset )
	local ragdoll = entities.whole( prop ):uid() ~= prop:uid()
	-- held by a joint (a carousel on its hinge, a swing's seat on its ropes): turned about its middle as far as brings the point it met toward the aim,
	-- not as the eye turns, which would turn it about its hinge against the aim, the held point going the other way
	if physics:jointed() and not ragdoll and not turning then
		local now = transform.orientation
		local from, to = now:rotate( grab.offset ), hold - transform.position
		local axis = from:cross( to )
		local s = axis:norm()
		want = s > 1.0e-6 and Quaternion.axisAngle( axis * ( 1 / s ), math.atan2( s, from:dot( to ) ) ):multiply( now ) or now
		grab.turn = eye.orientation:inverse():multiply( want ) -- (as it is let go of to +use's turning)
		origin = hold - want:rotate( grab.offset )
	end
	origin, want = physics:heldThrough( eye.position, origin, want, holder:getComponent( "PhysicsBody" ) ) -- (gone through a portal the eye looks through, or across one either went through: held past it)
	physics:driveTo( origin, want, ragdoll and 0.1 or 0.05, 5000 * 0.0254, math.rad( 5000 ) )
	beam( eye, transform.position + transform.orientation:rotate( grab.offset ), grab.distance )
end )
