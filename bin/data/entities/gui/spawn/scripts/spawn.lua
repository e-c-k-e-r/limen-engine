-- the spawn menu: shown while Q is held (and once its search is typed into, until Q again or Escape; while editing, from one Q to the next), hidden otherwise; its props are the models under `spawn.models`, by folder, or found by their names
local ent = ent
local spec = ent:properties( "spawn", {
	models = { "valve://models/", "where the props are found" },
	mass = { 25.0, "a prop's mass when its model says none (its box is the model's)", min = 0 },
	reach = { 12.0, "how far from the eye a spawn may be, metres", min = 0 },
	icon = { 96, "a model's tile, pixels", min = 1 },
	entities = { nil, "what the Entities tab spawns: each { name, file }", kind = "json", file = function( entities ) -- each one's file, which an export packs
		local files = {}
		for _, entity in ipairs( entities or {} ) do files[#files + 1] = entity.file end
		return files
	end },
} )
local player = ent:getParent()
local menu = ent:panel()
local folders, models, search, list = ent:panel( "folders" ), ent:panel( "models" ), ent:panel( "search" ), ent:panel( "entities" )
local reach = spec.reach or 12

-- where the player looks: what the eye's ray hits first, or as far as it reaches; a little back toward the eye and up off it
local function lookedAt()
	local eye = player:getComponent( "Camera" ).transform:flatten()
	local axes = eye:axes()
	local _, depth = player:getComponent( "PhysicsBody" ):rayCast( eye.position, axes.forward * reach )
	local distance = ( depth and depth >= 0 ) and depth or reach
	local at = eye.position + axes.forward * math.max( 1, distance - 0.75 )
	return { at.x, at.y + 0.5, at.z }
end
-- while editing, what is spawned is the editor's add (at its pivot, undone and saved as any): `file` a description or a model, `prop` a game's model
local function spawn( definition, file, prop )
	if editor.editing() then
		editor.add( file, prop ) -- (what fails, the editor's notice says)
		return
	end
	definition.transform = { position = lookedAt() }
	entities.currentScene():loadChild( definition )
end
-- a model whose physics joins solids at its bones is a ragdoll, its bones' bodies (Garry's Mod's prop_ragdoll); else a prop, one body
local function prop( path )
	local name = string.match( path, "([^/]+)%.mdl$" ) or path
	local model = "valve://" .. path
	local described = { key = path, exporter = { enabled = false, unwrap = false, optimize = false }, baking = { enabled = false } }
	local metadata = { graph = described }
	if graph.ragdoll( model ) then
		described.renderer = { skinned = true }
		described.physics = { ragdoll = true }
	else
		metadata.holdable = true
		metadata.physics = { type = "bounding box", mass = spec.mass or 25, ["model mass"] = true } -- (fitted to the model once it is in, its own mass when it says one)
	end
	spawn( { type = "Object", name = name, import = "/model.json", assets = { model }, metadata = metadata }, model, true )
end

-- the models, by their folders
local byFolder, all = {}, vfs.list( spec.models or "valve://models/", "mdl", true )
for i = 1, #all do
	local folder = string.match( all[i], "^(.*)/[^/]+$" ) or ""
	byFolder[folder] = byFolder[folder] or {}
	table.insert( byFolder[folder], all[i] )
end
-- as a tree: a node a folder, its count of models with it
local function grow( prefix, depth )
	local names, seen = {}, {}
	for folder in pairs( byFolder ) do
		if string.sub( folder, 1, #prefix ) == prefix then
			local rest = string.sub( folder, #prefix + 1 )
			local first = string.match( rest, "^([^/]+)" )
			if first and not seen[first] then seen[first] = true; table.insert( names, first ) end
		end
	end
	table.sort( names )
	local nodes = {}
	for _, name in ipairs( names ) do
		local path = prefix .. name
		local count = byFolder[path] and #byFolder[path] or 0
		local node = { text = count > 0 and ( name .. "  (" .. count .. ")" ) or name, value = path }
		local children = grow( path .. "/", depth + 1 )
		if #children > 0 then node.children = children end
		table.insert( nodes, node )
	end
	return nodes
end
local top = string.match( spec.models or "valve://models/", "://(.*)$" ) or "models/"
folders:set( "items", grow( top, 0 ) )

-- a tile a model (at most `cap`), its path when the mouse rests on it: its icon once it is drawn (graph.icon: on the async thread, two at a time,
-- cached in data/cache/icons), its name until then
local tile, waiting = spec.icon or 96, {}
local function show( paths, cap )
	for _, child in ipairs( models:children() ) do child:remove() end
	models:set( "scrolled", 0 )
	waiting = {}
	for i = 1, math.min( #paths, cap or 400 ) do
		local path = paths[i]
		local button = models:add( { kind = "button", text = string.match( path, "([^/]+)%.mdl$" ) or path, tooltip = path, size = { tile, tile } } )
		button:on( "click", function() prop( path ) end )
		table.insert( waiting, { button = button, model = "valve://" .. path } )
	end
end
-- a few of those waiting asked each frame, in order (what is at the top first)
local function icons()
	local asked = 0
	local i = 1
	while i <= #waiting and asked < 6 do
		local w = waiting[i]
		local file, failed = graph.icon( w.model, 128 )
		asked = asked + 1
		if file ~= "" then w.button:set( "icon", file ); w.button:set( "text", "" ); table.remove( waiting, i )
		elseif failed then table.remove( waiting, i )
		else i = i + 1 end
	end
end
folders:on( "change", function( self, e ) if e.value then show( byFolder[e.value] or {} ) end end )
search:on( "change", function( self, e )
	local wanted = string.lower( e.value or "" )
	if #wanted < 2 then return end
	local found = {}
	for i = 1, #all do if string.find( string.lower( all[i] ), wanted, 1, true ) then table.insert( found, all[i] ) end end
	show( found, 200 )
end )

-- the entities: a button each; then the characters each game add-on that is on gives (its entities/spawn/<group>/<name>.json), by group, stood on
-- what is under where the player looks
for _, entity in ipairs( spec.entities or {} ) do
	local button = list:add( { kind = "button", text = entity.name, tooltip = entity.file } )
	button:on( "click", function() spawn( { import = entity.file }, entity.file, false ) end )
end
local function grounded( definition )
	local at = lookedAt()
	local _, depth = player:getComponent( "PhysicsBody" ):rayCast( Vector3f( at[1], at[2], at[3] ), Vector3f( 0, -8, 0 ) )
	if depth and depth >= 0 then at[2] = at[2] - depth end
	definition.transform = { position = at }
	entities.currentScene():loadChild( definition )
end
local characters = vfs.list( "/entities/spawn/", "json", true )
table.sort( characters )
local group = nil
for _, file in ipairs( characters ) do
	local folder, name = string.match( file, "/spawn/(.-)/([^/]+)%.json$" )
	if folder and folder ~= group then
		group = folder
		list:add( { kind = "label", text = folder, size = { "100%", 22 }, textColor = { 0.75, 0.77, 0.82, 1 } } )
	end
	local button = list:add( { kind = "button", text = name or file, tooltip = file } )
	button:on( "click", function() if editor.editing() then editor.add( file, false ) else grounded( { import = file } ) end end )
end

-- the weapons: what can be given (inventory.offers: the engine's tools, each game add-on's that is on), by group, listed again as it opens; one clicked
-- is put in the world where the player looks (a weapon, ammo, a kit to walk over or use), one right clicked given to the player and taken in hand
local weapons = ent:panel( "weapons" )
local function give( file )
	local item = inventory.make( player, file )
	if not item then return end
	local items = inventory.items( player )
	for i = 1, #items do if items[i] == item then inventory.select( player, i ) break end end
end
local function listWeapons()
	for _, child in ipairs( weapons:children() ) do child:remove() end
	local group = nil
	for _, one in ipairs( inventory.offers() ) do
		if one.group ~= group then
			group = one.group
			weapons:add( { kind = "label", text = group, size = { "100%", 22 }, textColor = { 0.75, 0.77, 0.82, 1 } } )
		end
		local button = weapons:add( { kind = "button", text = one.name, tooltip = one.file } )
		button:on( "click", function() spawn( { import = one.file }, one.file, false ) end )
		button:on( "context", function() give( one.file ) end )
	end
end

-- shown while Q is held, when the player has control (not over another menu); once its search is typed into it stays, until Q is pressed again or Escape;
-- while editing, a Q opens it and the next closes it
local shown, locked, was, quiet = false, false, false, 0
local function open( on )
	if on == shown then return end
	shown, locked = on, false
	menu:set( "visible", on )
	ent:panel( "hint" ):set( "visible", not editor.editing() ) -- (play's: where you look, Q held)
	if on then menu:set( "alpha", 0 ); menu:animate( { alpha = 1 }, 0.12 ); listWeapons() end
end
menu:on( "back", function() open( false ) end )
ent:bind( "tick", function()
	if shown and #waiting > 0 then icons() end
	-- (while the search has the keyboard Q reads as up, and for a frame after: a Q held through it is not a press)
	if shown and search:get( "typing" ) then locked, quiet = true, 3; return end
	local held = inputs.action( "spawnmenu" ) -- (+spawnmenu: Q)
	local pressed = held and not was and quiet == 0
	was = held
	if quiet > 0 then quiet = quiet - 1 end
	if not shown then
		local state = player:getComponent( "PlayerInputBehavior::State" )
		if pressed and editor.editing() then open( true ); locked = true -- (a press: the Q that closed it, still held, does not open it again)
		elseif held and state and state.control then open( true ) end
	elseif locked then if pressed then open( false ) end
	elseif not held then open( false ) end
end )
