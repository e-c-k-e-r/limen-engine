-- the pause menu: its panels are main.json's; this fades and slides them in, makes the sounds, saves the game, opens Load Game, and closes it (Close, Escape, `menu:Close.%UID%`): faded out, then what a close asks for, then gone
local ent = ent
local sound = ent:loadChild( "./sound.json", true )
local function play( name ) sound:callHook( "sound:Emit.%UID%", { filename = "/ui/" .. name .. ".ogg" } ) end

local menu = ent:panel()
menu:set( "alpha", 0 )
menu:animate( { alpha = 1 }, 0.5 )
for name, from in pairs( { title = { -400, 0 }, options = { -400, 0 }, bar = { -200, 0 }, [ "circle-out" ] = { 0, 600 }, [ "circle-in" ] = { 0, 600 } } ) do
	local panel = ent:panel( name )
	local at = panel:get( "position" )
	panel:set( "position", { at[1] + from[1], at[2] + from[2] } )
	panel:animate( { position = at }, 0.5 )
end

-- a hook called when it is gone: { name, payload, scope = "scene" | "parent" | nil (this), delay }
local function after( callback )
	if not callback or not callback.name then return end
	local target = ent
	if callback.scope == "scene" then target = entities.currentScene() elseif callback.scope == "parent" then target = ent:getParent() end
	if callback.delay then target:queueHook( callback.name, callback.payload or {}, callback.delay ) else target:callHook( callback.name, callback.payload or {} ) end
end
local closing = false
local function close( callback )
	if closing then return end
	closing = true
	menu:animate( { alpha = 0 }, 0.4, "smooth", function()
		after( callback )
		entities.destroy( ent )
	end )
end
ent:addHook( "menu:Close.%UID%", function( payload ) close( payload and payload.callback ) end )
menu:on( "back", function() close() end )
ent:panel( "close" ):on( "click", function() close() end )
ent:panel( "quit" ):on( "click", function() close( { name = "game:Scene.Load", payload = { scene = "StartMenu" }, scope = "scene" } ) end )
ent:panel( "settings" ):on( "click", function() ent:callHook( "menu:Open", { name = "settings" } ) end ) -- (over this one, which stays)
-- Save Game: the scene as it is, its frame the save's picture (this menu is not in it); Load Game: the play menu on its saves, over this one
local note = ent:panel( "note" )
ent:panel( "save" ):on( "click", function()
	local report = save.write()
	local saved = report.save or {}
	note:set( "text", ( saved.file or "" ) ~= "" and ( "Saved: " .. ( saved.name or "" ) .. ", " .. ( saved.date or "" ) ) or ( "Not saved: " .. ( report.why or "" ) ) )
end )
ent:panel( "load" ):on( "click", function() ent:callHook( "menu:Open", { name = "play", metadata = { play = { tab = "load" } } } ) end )

for _, name in ipairs( { "close", "save", "load", "settings", "quit" } ) do
	local button = ent:panel( name )
	button:on( "enter", function() play( "buttonrollover" ) end )
	button:on( "select", function() play( "buttonrollover" ) end )
	button:on( "click", function() play( "buttonclickrelease" ) end )
end

local outer, inner = ent:panel( "circle-out" ), ent:panel( "circle-in" )
local turned = 0
ent:bind( "tick", function()
	turned = turned + time.delta() * 0.72
	outer:set( "turn", turned )
	inner:set( "turn", -turned )
end )
