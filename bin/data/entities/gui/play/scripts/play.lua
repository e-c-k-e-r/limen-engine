-- the play menu: New Game's rows are game.list()'s (a scene that says it is playable, or a map its template runs: its icon, its name, the game it is of), the
-- one engine.scenes.play names chosen first; Load Game's are save.list()'s, newest first (the frame at save time, what it is of, when). Start or Load (or a
-- double click, Enter) begins the chosen one; Escape, Close or its close box shut it
local ent = ent
local opened = ent:properties( "play", { tab = { "", "the tab it opens on: new, load" } } )
local menu, window, tabs = ent:panel(), ent:panel( "window" ), ent:panel( "tabs" )
local games, saves = ent:panel( "games" ), ent:panel( "saves" )
local go, note = ent:panel( "go" ), ent:panel( "note" )
local ROW = 56 -- a row with an icon's height, the icon as tall
local listed = { games = game.list(), saves = save.list() }
-- a row: its cells, its entry's place in the list as its value (what a sort by a column keeps), an icon when it has one
local function rowOf( i, cells, icon )
	icon = icon or ""
	return { cells = cells, value = i, icon = icon, height = icon ~= "" and ROW or nil }
end

-- New Game: what engine.scenes.play names is chosen first, a scene or a map by its name (a template's first map for the template)
local items, chosen = {}, -1
local first = string.lower( settings.get( "engine.scenes.play" ) or "" )
for i, entry in ipairs( listed.games ) do
	items[i] = rowOf( i, { entry.name or "", entry.of or "" }, entry.icon )
	if chosen < 0 and ( string.lower( entry.scene or "" ) == first or ( ( entry.map or "" ) ~= "" and string.lower( entry.name or "" ) == first ) ) then chosen = i - 1 end
end
games:set( "items", items )
games:set( "chosen", chosen )

-- Load Game: newest first
items = {}
for i, entry in ipairs( listed.saves ) do items[i] = rowOf( i, { entry.name or "", entry.date or "" }, entry.icon ) end
saves:set( "items", items )
saves:set( "chosen", #items > 0 and 0 or -1 )

local function loading() return ( tabs:get( "active" ) or 0 ) == 1 end
local function entryOf( list, entries ) return ( list:get( "chosen" ) or -1 ) >= 0 and entries[list:get( "value" ) or 0] or nil end
local function shown()
	local list = loading() and saves or games
	go:set( "text", loading() and "Load" or "Start" )
	go:set( "enabled", ( list:get( "chosen" ) or -1 ) >= 0 )
	note:set( "text", loading() and #listed.saves == 0 and "No saves yet" or "" )
end
if opened.tab == "load" then tabs:set( "active", 1 ) end
shown()

-- what is chosen begun: a new game in its scene (a template with its map), a save loaded
local begun = false
local function begin()
	if begun then return end
	if loading() then
		local entry = entryOf( saves, listed.saves )
		if not entry then return end
		local why = save.load( entry.file )
		if why ~= "" then note:set( "text", why ) return end
	else
		local entry = entryOf( games, listed.games )
		if not entry then return end
		ent:queueHook( "game:Scene.Load", { scene = entry.scene, map = entry.map or "" }, 0.125 )
	end
	begun = true
	go:set( "enabled", false )
end
tabs:on( "change", function() shown() end )
games:on( "change", function() shown() end )
saves:on( "change", function() shown() end )
games:on( "use", function() begin() end )
saves:on( "use", function() begin() end )
go:on( "click", function() begin() end )

-- opened: faded in; closed: faded out, then gone
menu:set( "alpha", 0 )
menu:animate( { alpha = 1 }, 0.2 )
local closing = false
local function close()
	if closing or begun then return end
	closing = true
	menu:animate( { alpha = 0 }, 0.2, "smooth", function() entities.destroy( ent ) end )
end
menu:on( "back", function() close() end )
window:on( "close", function() close() end )
ent:panel( "close" ):on( "click", function() close() end )
