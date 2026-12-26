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

-- the hands: what +use took hold of (or the gravity gun caught, items/scripts/gravgun.lua), carried before the eye
local hands = {
	distance = 0,
	scrollSpeed = 32,
	rotate = false,
}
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

-- a prop taken hold of: held where it is, weightless until let go
local function takeHold( prop )
	carry.uid = prop:uid()
	hands.distance = (ent:getComponent("Transform").position - prop:getComponent("Transform"):flatten().position):norm()
	prop:getComponent("PhysicsBody"):enableGravity(false)
end
-- what the hands carry let go of, thrown along the eye at `force` (an impulse a kilogram) or dropped; false when they carry nothing
local function letGo( force )
	local prop = carry.uid ~= 0 and entities.get( carry.uid ) or nil
	carry.uid = 0
	if not prop then return false end
	local propPhysics = prop:getComponent("PhysicsBody")
	propPhysics:enableGravity(true)
	if force then
		local eye = fixedCamera and ent:getComponent("Transform"):flatten() or camera.transform:flatten()
		propPhysics:applyImpulse( eye:axes().forward * propPhysics:getMass() * force )
		playUiSound("phys_launch"..math.random(1,4))
	end
	return true
end
-- the gravity gun's asks of the hands: take hold of what it caught, launch what they carry
ent:addHook( "player:Carry.%UID%", function( payload )
	local prop = entities.get( payload.uid )
	if prop and carry.uid == 0 then takeHold( prop ) end
end )
ent:addHook( "player:Throw.%UID%", function( payload ) letGo( payload.force or 50 ) end )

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

-- what the hands carry follows the eye: the wheel brings it nearer or farther, +attack3 turns it with the view; +attack throws it when nothing in hand does
local function tickHands( transform, axes )
	if carry.uid == 0 then return end
	local prop = entities.get( carry.uid )
	if not prop then carry.uid = 0 return end -- gone while held
	local wheel = inputs.analog("MouseWheel")
	if wheel ~= 0 then hands.distance = hands.distance + (wheel / 120 * hands.scrollSpeed) * time.delta() end
	if inputs.action("attack3") then hands.rotate = not hands.rotate end
	if inputs.action("attack") and not inventory.held( ent ) and timers.throw:elapsed() > 0.5 then
		timers.throw:reset()
		letGo( 50 )
		return
	end
	local propTransform = prop:getComponent("Transform")
	local propPhysics = prop:getComponent("PhysicsBody")
	if hands.rotate then propTransform.orientation = camera.transform:flatten().orientation end
	local target = transform.position + (axes.forward * hands.distance)
	local offset = target - propTransform:flatten().position
	propPhysics:applyImpulse((offset * 15.0 + propPhysics:getVelocity() * -2.0) * propPhysics:getMass() * time.delta())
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

local footstepTimer = 0.0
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

	if not isWalking or isNoclipped then
		footstepTimer = 0.0
		return
	end

	footstepTimer = footstepTimer - time.delta()

	if not isFloored then return end

	if footstepTimer > 0.0 then return end

	-- in water what is stepped in is the water (UpdateStepSound): at the waist Wade.Step at 0.65 every 600 ms, at the feet Water.Step at 0.2 (0.5 running: from 220 units a second) every 400 ms (300 running); the
	-- step is 100 ms longer and 0.65 as loud ducking, and it is heard from 90 units a second (60 ducking)
	if waterLevel == 1 or waterLevel == 2 then
		if physicsBody:getVelocity():norm() < ( isCrouching and 60 or 90 ) * 0.0254 then return end
		local fast = physicsBody:getVelocity():norm() >= 220 * 0.0254
		local wade = waterLevel == 2
		playSoundScript( ( wade and "Wade" or "Water" ) .. ( waterStepLeft and ".StepLeft" or ".StepRight" ), ( wade and 0.65 or ( fast and 0.5 or 0.2 ) ) * ( isCrouching and 0.65 or 1.0 ) )
		waterStepLeft = not waterStepLeft
		footstepTimer = ( wade and 0.6 or ( fast and 0.3 or 0.4 ) ) + ( isCrouching and 0.1 or 0.0 )
		return
	end

	playFootstepSound( getFloorMaterial(), isCrouching )

	if isRunning then
		footstepTimer = 0.3
	elseif isCrouching then
		footstepTimer = 0.6
	else
		footstepTimer = 0.45
	end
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
		elseif prop:property("holdable") and not prop:property("item.take") then -- (an item to take is taken, its own Use)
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