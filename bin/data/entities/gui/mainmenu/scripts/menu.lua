-- the start menu: its panels are menu.json's; this fades and slides them in, makes the background glow, turns the circles (faster under the mouse) and makes the sounds
local ent = ent
local sound = ent:loadChild( "./sound.json", true )
local function play( name ) sound:callHook( "sound:Emit.%UID%", { filename = "/ui/" .. name .. ".wav" } ) end

local menu = ent:panel()
menu:set( "alpha", 0 )
menu:animate( { alpha = 1 }, 0.67 )
for name, from in pairs( { title = { 0, -300 }, options = { -600, 0 }, [ "circle-out" ] = { 0, 600 }, [ "circle-in" ] = { 0, 600 } } ) do
	local panel = ent:panel( name )
	local at = panel:get( "position" )
	panel:set( "position", { at[1] + from[1], at[2] + from[2] } )
	panel:animate( { position = at }, 0.67 )
end

for _, name in ipairs( { "start", "settings", "addons", "quit" } ) do
	local button = ent:panel( name )
	button:on( "enter", function() play( "buttonrollover" ) end )
	button:on( "select", function() play( "buttonrollover" ) end )
	button:on( "click", function() play( "buttonclickrelease" ) end )
end

-- Start: the play menu, New Game (what engine.scenes.play names chosen first: configs/scenes.json, the Dreamcast's its own) and Load Game
ent:panel( "start" ):on( "click", function() ent:callHook( "menu:Open", { name = "play" } ) end )

local background, outer, inner = ent:panel( "background" ), ent:panel( "circle-out" ), ent:panel( "circle-in" )
local fast, turned = false, 0
outer:on( "enter", function() fast = true end )
outer:on( "leave", function() fast = false end )
ent:bind( "tick", function()
	local glow = 1 + math.sin( 1.25 * time.current() ) * 0.125
	background:set( "color", { glow, glow, glow, 1 } )
	turned = turned + time.delta() * ( fast and 14.3 or 0.72 )
	outer:set( "turn", turned )
	inner:set( "turn", -turned )
end )
