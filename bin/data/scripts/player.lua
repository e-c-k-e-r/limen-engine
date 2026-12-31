local ent = ent
local physicsBody = ent:getComponent("PhysicsBody")
local camera = ent:getComponent("Camera")
local cameraState = ent:getComponent("PlayerCameraBehavior::State")
local moveStates = ent:getComponent("PlayerMovementBehavior::State")
local fixedCamera = cameraState and cameraState.fixed or false

-- setup all timers
local timers = {
	flashlight = Timer.new(),
	throw = Timer.new()
}
if not timers.flashlight:running() then timers.flashlight:start(); end
if not timers.throw:running() then timers.throw:start(); end

-- the hands: what +use took hold of, carried before the eye as Half-Life 2's player pickup carries it (game/server/hl2/weapon_physcannon.cpp's
-- CPlayerPickupController and CGrabController; Source units noted, metres here): it weighs a kilogram while held, floats where the hold puts it,
-- keeps how it was turned to the player's facing (not the eye's pitch), turned to the nearest axis within 30 degrees; let go when held back too long
local UNIT = 0.0254
local hands = { mass = 0, turn = nil, upright = false, inside = nil, error = 0, since = 0 }
-- what they carry, 0 nothing (the gravity gun reads it)
local carry = ent:properties( "carry", { uid = { 0, "what the hands carry, 0 nothing", min = 0 } } )
-- setup light
local light = { entity = nil }
for k, v in pairs(ent:getChildren()) do
	if type(v) == "table" and v:name() == "Light" then light.entity = v end
end
if light.entity == nil then
	light.entity = ent:loadChild("ent://playerLight.json",true)
end

light.metadata = light.entity:getComponent("LightBehavior::State")
light.transform = light.entity:getComponent("Transform")
light.power = light.metadata.power
light.metadata.power = 0

-- UI sound helpers
local playUiSound = function( key, loop )
	ent:callHook("sound:Emit.%UID%", {
		filename = string.resolveURI("/ui/" .. key .. ".ogg"),
		spatial = true, streamed = true, volume = "sfx", loop = loop or false
	}, 0)
end

-- the player's facing: its eye's turn about up alone
local function facingOf( eye )
	local forward = eye:axes().forward
	return Quaternion.axisAngle( Vector3f( 0, 1, 0 ), math.atan2( forward.x, forward.z ) )
end
local function centreOf( physics ) local b = physics:bounds() return ( b.min + b.max ) * 0.5, ( b.max - b.min ) * 0.5 end
-- a turn as near an axis as it is within 30 degrees: its forward first, then its up about it (AlignAngles, DOT_30DEGREE)
local function aligned( turn )
	local function nearest( v ) for _, axis in ipairs( { Vector3f( 1, 0, 0 ), Vector3f( 0, 1, 0 ), Vector3f( 0, 0, 1 ) } ) do local d = v:dot( axis ) if math.abs( d ) > 0.866 then return axis * ( d > 0 and 1 or -1 ) end end return nil end
	local function onto( from, to ) local axis = from:cross( to ) local s = axis:norm() if s < 1e-5 then return nil end return Quaternion.axisAngle( axis * ( 1 / s ), math.atan2( s, from:dot( to ) ) ) end
	local forward = turn:rotate( Vector3f( 0, 0, 1 ) )
	local to = nearest( forward )
	if to then local r = onto( forward, to ) if r then turn = r:multiply( turn ) end end
	forward = turn:rotate( Vector3f( 0, 0, 1 ) )
	local up = turn:rotate( Vector3f( 0, 1, 0 ) )
	to = nearest( up )
	if to and math.abs( to:dot( forward ) ) < 0.5 then local r = onto( up, to ) if r then turn = r:multiply( turn ) end end
	return turn
end
-- where the hands hold it: before the eye (its pitch kept within 75 degrees), as far as the player's reach (0.575 m, its box's half diagonal)
-- and how far it sticks out toward it, plus 0.61 m (24 u); half of that much nearer when a wall is closer; not within its reach of the player's middle
local function holdPoint( eye, physics )
	local forward = eye:axes().forward
	local limit = math.sin( math.rad( 75 ) )
	if math.abs( forward.y ) > limit then
		local flat = Vector3f( forward.x, 0, forward.z ):normalize()
		local y = forward.y > 0 and limit or -limit
		forward = flat * math.sqrt( 1 - y * y ) + Vector3f( 0, y, 0 )
	end
	local _, half = centreOf( physics )
	local r = 22.6 * UNIT + math.abs( forward.x ) * half.x + math.abs( forward.y ) * half.y + math.abs( forward.z ) * half.z
	local distance = 24 * UNIT + r
	local _, wall = physicsBody:rayCast( eye.position, forward * ( 12 * UNIT + r ), 1 ) -- (the still world's only)
	if wall and wall >= 0 then distance = 0.5 * r end
	local point = eye.position + forward * distance
	local middle = ent:getComponent( "Transform" ):flatten().position
	local across = Vector3f( point.x - middle.x, 0, point.z - middle.z )
	local far = across:norm()
	if far < r and far > 0 then point = point + across * ( ( r - far ) / far ) end
	return point
end
local function eyeOf() return fixedCamera and ent:getComponent( "Transform" ):flatten() or camera.transform:flatten() end

-- how what is taken is carried: its own turn to the facing (`carried.turn`: a car battery's), or upright as the eye looks (`carried.upright`, a
-- floor turret taken not upright); nil, false: its turn as taken
local function preferred( prop, orientation )
	local turn = prop:property( "carried.turn" )
	if type( turn ) == "table" and turn[1] then return Quaternion( turn[1], turn[2], turn[3], turn[4] ), false end
	return nil, prop:property( "carried.upright" ) == true and orientation:rotate( Vector3f( 0, 1, 0 ) ).y <= 0.9
end
-- its turn as the eye looks: upright, facing where it looks, pitched up with it as it looks up (a turret's PreferredCarryAngles); else its turn to the facing
local function carriedTurn( eye, turn, upright )
	if upright then return eye:axes().forward.y >= 0 and eye.orientation or facingOf( eye ) end
	return facingOf( eye ):multiply( turn )
end

-- a prop taken hold of: a kilogram while held, weightless, its turn to the player's facing kept (aligned), or as it prefers
local function takeHold( prop )
	local physics = prop:getComponent( "PhysicsBody" )
	local transform = prop:getComponent( "Transform" ):flatten()
	carry.uid = prop:uid()
	ent:setProperty( "inventory.carrying", carry.uid ) -- (what is in hand holds its fire: +attack throws, +attack2 drops)
	hands.mass = physics:getMass()
	local turn, upright = preferred( prop, transform.orientation )
	hands.turn = turn or aligned( facingOf( eyeOf() ):inverse():multiply( transform.orientation ) )
	hands.upright = upright
	hands.inside = transform.orientation:inverse():rotate( centreOf( physics ) - transform.position ) -- (its centre in its own axes, as it was taken)
	hands.error, hands.since = 0, time.current()
	physics:setMass( 1 )
	physics:enableGravity( false )
	prop:fire( "OnPlayerPickup", nil, ent:uid() ) -- (Source's prop: a hint it shows goes as it is taken up)
end
-- what the hands carry let go of: thrown along the eye (player_throwforce 1000 u times its mass from half to four, a spin), or dropped; false when
-- they carry nothing
local function letGo( throw )
	local prop = carry.uid ~= 0 and entities.get( carry.uid ) or nil
	carry.uid = 0 -- (what is in hand fires again once the triggers are let go: tickHands)
	if not prop or not prop:hasComponent( "PhysicsBody" ) then return false end
	local physics = prop:getComponent( "PhysicsBody" )
	physics:stopDriving()
	physics:setMass( hands.mass )
	physics:enableGravity( true )
	prop:fire( "OnPhysGunDrop", nil, ent:uid() ) -- (Source's, as the player's hands let go too)
	if throw then
		local factor = 0.5 + ( math.min( math.max( hands.mass, 0.5 ), 15 ) - 0.5 ) / 14.5 * 3.5
		physics:applyImpulse( eyeOf():axes().forward * ( 1000 * UNIT * factor ) )
		local spin = Vector3f( math.random() * 2 - 1, math.random() * 2 - 1, math.random() * 2 - 1 )
		if spin:norm() > 0 then physics:applyAngularVelocity( Quaternion.axisAngle( spin:normalize(), math.rad( 10 ) * factor ), 0.1 ) end
	end
	return true
end
-- the gravity gun's asks of the hands: take hold of what it caught, throw what they carry
ent:addHook( "player:Carry.%UID%", function( payload )
	local prop = entities.get( payload.uid )
	if prop and carry.uid == 0 then takeHold( prop ) end
end )
ent:addHook( "player:Throw.%UID%", function( payload ) letGo( true ) end )

local function tickFlashlight( transform, axes, inputState )
	if light.enabled then
		-- a spot lights a cone about its forward, from its apex: at the eye, a little to the right and down (a lamp held in the hand, not a bulb in the head), pointing where the camera does
		light.transform.position = transform.position + axes.forward * 0.1 + axes.right * 0.15 - axes.up * 0.15
		light.transform.orientation = transform.orientation
	end

	-- the flashlight: +flashlight (F)
	if timers.flashlight:elapsed() > 0.5 and inputs.action("flashlight") then
		timers.flashlight:reset()
		light.enabled = (light.metadata.power ~= light.power)
		light.metadata.power = light.enabled and light.power or 0
		playUiSound("flashlight")
	end
end

-- what the hands carry, floated to where the hold puts it each physics step (no faster than 25.4 m/s nor 3600 degrees a second), turned as the
-- player faces; +attack throws it, +attack2 drops it (what is in hand holds its fire meanwhile); held back too long (filtered past 0.305 m, 12 u, after a
-- second), let go
local function tickHands( transform, axes )
	if carry.uid == 0 then
		if ( ent:property( "inventory.carrying" ) or 0 ) ~= 0 and not inputs.action( "attack" ) and not inputs.action( "attack2" ) then ent:setProperty( "inventory.carrying", 0 ) end
		return
	end
	local prop = entities.get( carry.uid )
	if not prop or not prop:hasComponent( "PhysicsBody" ) then letGo( false ) return end -- gone while held
	local physics = prop:getComponent( "PhysicsBody" )
	if physics:frozen() then letGo( false ) return end
	-- (whatever is in hand: it holds its fire while the hands carry, as Source's player runs no weapon while it uses its pickup)
	if inputs.action( "attack" ) and timers.throw:elapsed() > 0.5 then timers.throw:reset() letGo( true ) return end
	if inputs.action( "attack2" ) then letGo( false ) return end
	local eye = eyeOf()
	local target = holdPoint( eye, physics )
	local want = carriedTurn( eye, hands.turn, hands.upright )
	local origin
	origin, want = physics:heldThrough( eye.position, target - want:rotate( hands.inside ), want, physicsBody ) -- (gone through a portal the eye looks through, or across one either went through: held past it)
	physics:driveTo( origin, want, 0, 1000 * UNIT, math.rad( 3600 ) )
	local now = time.current()
	if now - hands.since > 1 then
		local dt = math.max( time.delta(), 1 / 240 )
		local centre = centreOf( physics )
		-- (how far it is from where it is held: past a portal, there)
		hands.error = ( 1 - dt ) * hands.error + dt * ( origin + want:rotate( hands.inside ) - centre ):norm()
		if hands.error > 12 * UNIT then letGo( false ) return end
	end
end

-- Source's own sounds for what the player does at a ladder and in water, by the names the game gives them (a sound script: `Ladder.StepLeft`, `Player.Swim`, in the game's archives' scripts/sounds/*.txt, which say the
-- waves to choose from, how loud and how high). What plays when is what Source's movement does (the SDK's CGameMovement and CBasePlayer::UpdateStepSound, in baseplayer_shared.cpp): the units here are metres, a
-- Source unit is 0.0254 of one

-- plays a sound of a script (one of its waves, at a pitch and a volume in the ranges it says, resolved by the engine: `script:`; `volume` is what the caller says when it is
-- not the script's, as a footstep's is): its file, nil when the game has none
local function playSoundScript( name, volume, loop )
	local filename = ent:playSound( "script:" .. name, { spatial = not loop, unique = loop or false, loop = loop or false, volume = volume } )
	return filename ~= "" and filename or nil
end

-- a ladder: Ladder.StepRight as it is taken hold of (CFuncLadder::PlayerGotOn), and while it moves along it, faster than 60 units a second, a step each 350 ms and 100 more on a ladder, alternating
-- Ladder.StepLeft and Ladder.StepRight at 0.5 of their volume (UpdateStepSound). Returns whether the player is on one: what it walks on is not walked on
local ladderStepTimer = 0.0
local ladderStepLeft = false
local wasClimbing = false
local function tickLadderSteps()
	local climbing = moveStates.climbing
	if climbing and not wasClimbing then playSoundScript( "Ladder.StepRight" ) end
	wasClimbing = climbing
	if not climbing then ladderStepTimer = 0.0; return false end
	ladderStepTimer = ladderStepTimer - time.delta()
	if ladderStepTimer > 0.0 then return true end
	if physicsBody:getVelocity():norm() < 60 * 0.0254 then return true end
	playSoundScript( ladderStepLeft and "Ladder.StepLeft" or "Ladder.StepRight", 0.5 )
	ladderStepLeft = not ladderStepLeft
	ladderStepTimer = 0.45
	return true
end

-- water, by how much of the body is in it (the physics world's: Source's levels are a point just over the feet, the middle of the hull, and the eyes at 64 of 72 units): 0 not, 1 the feet, 2 the waist, 3 the eyes
local waterLevel = 0
local inWater = false      -- (FL_INWATER)
local swimSoundTimer = 0.0
local airTime = 0.0
local underwaterSound = nil
local function tickWater( inputState )
	local submerged = physicsBody:getSubmerged()
	-- (a body that floats with its head out is at 0.85, and bobs: the levels above the feet are left only a little past where they are entered, or the eyes would go in and out of the water and its sound with them)
	local level = 0
	for i, from in ipairs( { 0.01, 0.5, 0.89 } ) do
		if submerged >= from + ( i == 1 and 0.0 or ( waterLevel >= i and -0.02 or 0.02 ) ) then level = i else break end
	end
	local dt = time.delta()
	swimSoundTimer = math.max( 0.0, swimSoundTimer - dt )
	if not moveStates.noclipped then
		-- (CGameMovement::FullWalkMove) Player.Swim as it goes into water and as it comes out of it altogether
		if ( waterLevel == 0 ) ~= ( level == 0 ) then playSoundScript( "Player.Swim" ) end
		-- (CheckJumpButton) a jump with the waist in water is a stroke, at most once a second
		if level >= 2 and inputState.jump and swimSoundTimer <= 0.0 then
			swimSoundTimer = 1.0
			playSoundScript( "Player.Swim" )
		end
		-- (CBasePlayer::UpdateUnderwaterState) Player.Wade as it wades in and as it wades out, not with the eyes under
		if level ~= 3 then
			if level == 0 then
				if inWater then playSoundScript( "Player.Wade" ); inWater = false end
			elseif not inWater then
				playSoundScript( "Player.Wade" )
				inWater = true
			end
		end
		-- (the client's SetPlayerUnderwater) Player.AmbientUnderWater is a loop while the eyes are under, and the breath it took is let out as they come up after twelve seconds (m_AirFinished: Player.DrownStart)
		if level == 3 then
			airTime = airTime + dt
			if not underwaterSound then underwaterSound = playSoundScript( "Player.AmbientUnderWater", nil, true ) or false end
		elseif waterLevel == 3 then
			if underwaterSound then ent:stopSound( underwaterSound ) end
			underwaterSound = nil
			if airTime > 12.0 then playSoundScript( "Player.DrownStart" ) end
			airTime = 0.0
		end
	end
	waterLevel = level
end

local footstepTimer = 0.0 -- (in water)
local stepsTaken = nil -- the movement's count of steps as last seen
local waterStepLeft = false
-- a step on what the player stands on: the sound its material's surface gives for a step (uf::graph::soundOf: what its importer says, a Source map's by its
-- materials' $surfaceprop, else the engine's own in sounds/surfaces.json), left and right in turn, half as loud ducking
local footstepLeft = false
local playFootstepSound = function( materialID, isCrouching )
	footstepLeft = not footstepLeft
	local stepSound = sound.waveOf( materialID, footstepLeft and "stepleft" or "stepright" )
	if stepSound.filename == "" then return end
	ent:callHook("sound:Emit.%UID%", {
		filename = stepSound.filename,
		spatial = true,
		streamed = false,
		volume = stepSound.volume * ( isCrouching and 0.5 or 1.0 ),
		pitch = stepSound.pitch,
		loop = false
	}, 0)
end

-- the material the player stands on (its place in the graph's storage), -1 when it is not a mesh's
local function getFloorMaterial()
	local collisionEvents = physicsBody:getCollisionEvents()
	for i, event in ipairs( collisionEvents ) do
		if event.normal.y <= -0.7 then
			local packedID = event.featureA or event.featureB
			local other = event.a == ent and event.a or event.b
			local collider = other:getCollider()

			if packedID ~= nil and collider.type == ShapeType.MESH then
				return graph.materialOf( collider:asMesh(), packedID )
			end
			break
		end
	end
	return -1
end

local airTime = 0.0

local tickFootsteps = function( inputState )
	local isWalking = moveStates.walking
	local isRunning = moveStates.running
	local isCrouching = moveStates.crouching
	local isFloored = moveStates.floored
	local isNoclipped = moveStates.noclipped

	tickWater( inputState )
	if tickLadderSteps() then
		wasFloored = isFloored
		footstepTimer = 0.0
		airTime = 0.0
		return
	end

	if not isNoclipped then
		if not isFloored then
			airTime = airTime + time.delta()
		end

		if isFloored and not wasFloored then
			if airTime > 0.15 then
				playFootstepSound( getFloorMaterial(), isCrouching )
				footstepTimer = isRunning and 0.3 or 0.45
			end
			airTime = 0.0
		end

		if not isFloored and wasFloored and inputState.jump then
			playFootstepSound( getFloorMaterial(), isCrouching )
		end
	end
	wasFloored = isFloored

	-- on the ground a step each one the movement takes (its game's way: by time as Source's, by its stride as System Shock 2's)
	local taken = moveStates.steps
	local stepped = stepsTaken ~= nil and taken ~= stepsTaken
	stepsTaken = taken

	if not isWalking or isNoclipped then
		footstepTimer = 0.0
		return
	end

	footstepTimer = footstepTimer - time.delta()

	if not isFloored then return end

	-- in water what is stepped in is the water (UpdateStepSound): at the waist Wade.Step at 0.65 every 600 ms, at the feet Water.Step at 0.2 (0.5 running: from 220 units a second) every 400 ms (300 running); the
	-- step is 100 ms longer and 0.65 as loud ducking, and it is heard from 90 units a second (60 ducking)
	if waterLevel == 1 or waterLevel == 2 then
		if footstepTimer > 0.0 then return end
		if physicsBody:getVelocity():norm() < ( isCrouching and 60 or 90 ) * 0.0254 then return end
		local fast = physicsBody:getVelocity():norm() >= 220 * 0.0254
		local wade = waterLevel == 2
		playSoundScript( ( wade and "Wade" or "Water" ) .. ( waterStepLeft and ".StepLeft" or ".StepRight" ), ( wade and 0.65 or ( fast and 0.5 or 0.2 ) ) * ( isCrouching and 0.65 or 1.0 ) )
		waterStepLeft = not waterStepLeft
		footstepTimer = ( wade and 0.6 or ( fast and 0.3 or 0.4 ) ) + ( isCrouching and 0.1 or 0.0 )
		return
	end

	if stepped then playFootstepSound( getFloorMaterial(), isCrouching ) end
end

ent:addHook( "entity:Use.%UID%", function( payload )
	if payload.user ~= ent:uid() then return end
	if moveStates.climbing or moveStates.mounting > 0.0 then return end -- (`use` took hold of a ladder, or let go of one: it is that, and not a use of what is in front of it)
	local held = inventory.held( ent )
	if held and held:property( "tool.holding" ) then return end -- (what is in hand holds something and +use is its: the physics gun turns it)

	print( "Use:", entities.get( payload.uid ) )

	local validUse = false
	if carry.uid == 0 and payload.depth > 0 then
		local prop = entities.get( payload.uid )
		if not prop then
		elseif prop:property("holdable") and not prop:property("item.take") and not ( prop:hasComponent( "PhysicsBody" ) and prop:getComponent( "PhysicsBody" ):frozen() ) then -- (an item to take is taken, its own Use; one held still stays)
			validUse = true
			takeHold( prop )
		else
			validUse = not string.matched( prop:name(), "/^worldspawn/" )
		end
	elseif carry.uid ~= 0 then
		validUse = letGo()
	end
	playUiSound(validUse and "select" or "deny")
end )

-- on tick
ent:bind( "tick", function(self)
	local inputs = ent:getComponent("PlayerInputBehavior::State")
	if not inputs or not inputs.control then return end

	local flattenedTransform = fixedCamera and ent:getComponent("Transform"):flatten() or camera.transform:flatten()
	local axes = flattenedTransform:axes()

	-- update flashlight
	tickFlashlight( flattenedTransform, axes, inputs )
	
	-- what the hands carry
	tickHands( flattenedTransform, axes )

	-- play footsteps
	tickFootsteps( inputs )
end )