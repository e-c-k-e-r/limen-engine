-- the physics gun (items/physgun.json), ticking only while in hand: +attack held takes hold of what the eye meets that moves (one it froze is let go
-- first) and holds it where it was along the eye, turned as the eye turns; the wheel brings it nearer or farther. +attack2 while holding freezes it where
-- it is and lets go; else it lets go of a frozen one the eye meets
local ent = ent
local reach = 64
local grab = { uid = 0, distance = 0, turn = nil }
local was = { attack = false, attack2 = false }

local function sound( holder, key )
	holder:callHook( "sound:Emit.%UID%", { filename = string.resolveURI( "/ui/" .. key .. ".ogg" ), spatial = true, streamed = true, volume = "sfx", loop = false }, 0 )
end
local function aimed( holder, eye )
	local prop, depth = holder:getComponent( "PhysicsBody" ):rayCast( eye.position, eye:axes().forward * reach )
	if depth >= 0 and prop and prop:uid() ~= holder:uid() and not string.matched( prop:name(), "/^worldspawn/" ) and prop:hasComponent( "PhysicsBody" ) then return prop end
	return nil
end
-- what it holds let go of, falling again (frozen: where it is)
local function letGo( freeze )
	local prop = grab.uid ~= 0 and entities.get( grab.uid ) or nil
	grab.uid = 0
	if not prop then return end
	local physics = prop:getComponent( "PhysicsBody" )
	physics:enableGravity( true )
	if freeze then physics:freeze( true ) end
end
ent:addHook( "item:Holster.%UID%", function( payload ) letGo( false ) end )

ent:bind( "tick", function( self )
	local holder = inventory.holder( ent )
	if not holder or inventory.held( holder ) ~= ent then letGo( false ) return end
	local control = holder:getComponent( "PlayerInputBehavior::State" )
	local attack, attack2 = inputs.action( "attack" ), inputs.action( "attack2" )
	local pressed2 = attack2 and not was.attack2
	local pressed = attack and not was.attack
	was.attack, was.attack2 = attack, attack2
	if not control or not control.control then letGo( false ) return end
	local eye = holder:getComponent( "Camera" ).transform:flatten()
	local forward = eye:axes().forward

	if grab.uid == 0 then
		if pressed then
			local prop = aimed( holder, eye )
			if not prop then return end
			local physics = prop:getComponent( "PhysicsBody" )
			if physics:frozen() then physics:freeze( false ) end
			if physics:getMass() <= 0 then return end -- (the world's, and what never moves)
			local transform = prop:getComponent( "Transform" ):flatten()
			grab.uid = prop:uid()
			grab.distance = ( transform.position - eye.position ):norm()
			grab.turn = eye.orientation:inverse():multiply( transform.orientation )
			physics:enableGravity( false )
			sound( holder, "select" )
			inventory.animate( ent, "fire" )
		elseif pressed2 then
			local prop = aimed( holder, eye )
			if prop and prop:getComponent( "PhysicsBody" ):frozen() then
				prop:getComponent( "PhysicsBody" ):freeze( false )
				sound( holder, "select" )
			end
		end
		return
	end
	local prop = entities.get( grab.uid )
	if not prop or not attack then letGo( false ) return end
	if pressed2 then letGo( true ) sound( holder, "select" ) return end
	local wheel = inputs.analog( "MouseWheel" )
	if wheel ~= 0 then grab.distance = math.max( 1, grab.distance + wheel / 120 * 0.5 ) end
	local transform = prop:getComponent( "Transform" )
	local physics = prop:getComponent( "PhysicsBody" )
	local target = eye.position + forward * grab.distance
	physics:setVelocity( ( target - transform:flatten().position ) * 12.0 )
	physics:setAngularVelocity( Quaternion() ) -- (none: it is turned with the eye)
	transform.orientation = eye.orientation:multiply( grab.turn )
end )
