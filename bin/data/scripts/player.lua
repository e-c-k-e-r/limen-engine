local ent = ent
local physicsBody = ent:getComponent("PhysicsBody")
local camera = ent:getComponent("Camera")
local cameraState = ent:getComponent("PlayerCameraBehavior::State")
local moveStates = ent:getComponent("PlayerMovementBehavior::State")
local fixedCamera = cameraState and cameraState.fixed or false

-- setup all timers
local timers = {
	holp = Timer.new(),
	flashlight = Timer.new(),
	physcannon = Timer.new()
}
if not timers.holp:running() then timers.holp:start(); end
if not timers.flashlight:running() then timers.flashlight:start(); end
if not timers.physcannon:running() then timers.physcannon:start(); end

-- setup held object locals
local heldObject = {
	uid = 0,
	distance = 0,
	smoothSpeed = 4,
	scrollSpeed = 32,
	momentum = Vector3f(0,0,0),
	rotate = false,
}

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

local pullDistance = 24
local catchDistance = ent:property( "use.length" ) -- (a pulled prop this near is held, as one used is: HL2's gravity gun catches what it pulls)

-- a prop taken hold of: held where it is, weightless until let go
local function takeHold( prop )
	heldObject.uid = prop:uid()
	heldObject.distance = (ent:getComponent("Transform").position - prop:getComponent("Transform"):flatten().position):norm()
	prop:getComponent("PhysicsBody"):enableGravity(false)
end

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

local function tickGravGun( transform, axes, inputState )
	local mouse1 = inputs.action("attack")
	local mouse2 = inputs.action("attack2")
	local mouse3 = inputs.action("attack3")
	local wheel = inputs.analog("MouseWheel")

	if heldObject.uid == 0 then
		if mouse2 then
			local prop, depth = physicsBody:rayCast( transform.position, axes.forward * pullDistance )
			if depth >= 0 and prop and not string.matched( prop:name(), "/^worldspawn/" ) then
				local propPhysics = prop:getComponent("PhysicsBody")
				local distanceSquared = (prop:getComponent("Transform").position - transform.position):magnitude()
				if prop:property("holdable") and distanceSquared <= catchDistance * catchDistance then
					-- (pulled on, it went faster the nearer it came, past the player and away)
					takeHold( prop )
					playUiSound("select")
				else
					propPhysics:applyImpulse( axes.forward * -propPhysics:getMass() * 500 / distanceSquared )

					if timers.physcannon:elapsed() > 1.0 then
						timers.physcannon:reset()
						playUiSound("phys_tooHeavy")
					end
				end
			end
		end
	else
		-- Held object logic (unchanged from your original, just cleaner scope)
		if wheel ~= 0 then heldObject.distance = heldObject.distance + (wheel / 120 * heldObject.scrollSpeed) * time.delta() end
		if mouse3 then heldObject.rotate = not heldObject.rotate end

		local prop = entities.get( heldObject.uid )
		if not prop then heldObject.uid = 0 return end -- gone while held
		local propTransform = prop:getComponent("Transform")
		local propPhysics = prop:getComponent("PhysicsBody")

		if mouse1 and timers.physcannon:elapsed() > 0.5 then
			timers.physcannon:reset()
			heldObject.uid = 0
			propPhysics:enableGravity(true)
			propPhysics:applyImpulse( axes.forward * propPhysics:getMass() * 50 )
			playUiSound("phys_launch"..math.random(1,4))
		else
			if heldObject.rotate then propTransform.orientation = camera.transform:flatten().orientation end

			local target = transform.position + (axes.forward * heldObject.distance)
			local offset = target - propTransform:flatten().position
			propPhysics:applyImpulse((offset * 15.0 + propPhysics:getVelocity() * -2.0) * propPhysics:getMass() * time.delta())
		end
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

	print( "Use:", entities.get( payload.uid ) )

	local validUse = false
	if heldObject.uid == 0 and payload.depth > 0 then
		local prop = entities.get( payload.uid )
		if not prop then
		elseif prop:property("holdable") then
			validUse = true
			takeHold( prop )
		else
			validUse = not string.matched( prop:name(), "/^worldspawn/" )
		end
	elseif heldObject.uid ~= 0 then
		validUse = true
		local prop = entities.get( heldObject.uid )
		if prop then prop:getComponent("PhysicsBody"):enableGravity(true) end
		heldObject.uid = 0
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
	
	-- update HOLP
	tickGravGun( flattenedTransform, axes, inputs )

	-- play footsteps
	tickFootsteps( inputs )
end )