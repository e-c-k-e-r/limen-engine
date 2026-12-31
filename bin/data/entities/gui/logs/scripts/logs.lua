-- the log book: a press of +logs (L) opens it, the next, Escape or Close closes it (when the player has control). The logs played to the player
-- (logs.entries), newest first by what they are kept under, a group's order its newest log's; one chosen shows its title and words, Play (or a
-- choice's Enter) plays it again
local ent = ent
local player = ent:getParent()
local menu, window, list = ent:panel(), ent:panel( "window" ), ent:panel( "list" )
local words, playButton, closeButton, note = ent:panel( "words" ), ent:panel( "play" ), ent:panel( "close" ), ent:panel( "note" )
local shown, was = false, false
local entries, order = {}, {} -- the book's, and its places in the list's order

-- its title's first line (System Shock 2's: who and when), the rest after it
local function headline( e )
	local first = ( e.title or "" ):match( "^[^\n]*" ) or ""
	local rest = ( e.title or "" ):sub( #first + 2 ):gsub( "\n", " " )
	return first .. ( rest ~= "" and ( "  " .. rest ) or "" )
end
local function selected()
	local chosen = list:get( "chosen" ) or -1
	if chosen < 0 then return nil end
	local place = list:get( "value" ) or 0
	return entries[place] and place or nil
end
local function showChosen()
	local place = selected()
	local e = place and entries[place] or nil
	playButton:set( "enabled", e ~= nil )
	words:set( "text", e and ( ( e.title or "" ) .. "\n" .. ( e.text or "" ) ) or ( #entries == 0 and "No logs yet" or "" ) )
end
local function refresh()
	entries = logs.entries( player )
	-- groups by their newest log, newest first; within each, newest first
	local newest, groups = {}, {}
	for i, e in ipairs( entries ) do
		local g = e.group or ""
		if newest[g] == nil then groups[#groups + 1] = g end
		newest[g] = math.max( newest[g] or -1, e.at or 0 )
	end
	table.sort( groups, function( a, b ) return newest[a] > newest[b] end )
	order = {}
	for _, g in ipairs( groups ) do
		local within = {}
		for i, e in ipairs( entries ) do if ( e.group or "" ) == g then within[#within + 1] = i end end
		table.sort( within, function( a, b ) return ( entries[a].at or 0 ) > ( entries[b].at or 0 ) end )
		for _, i in ipairs( within ) do order[#order + 1] = i end
	end
	local items = {}
	for k, i in ipairs( order ) do items[k] = { cells = { headline( entries[i] ), entries[i].group or "" }, value = i } end
	list:set( "items", items )
	list:set( "chosen", #items > 0 and 0 or -1 )
	note:set( "text", #entries == 1 and "1 log" or ( #entries .. " logs" ) )
	showChosen()
end
local function play()
	local place = selected()
	if place then logs.play( player, place ) end
end

local function open( on )
	if on == shown then return end
	shown = on
	if on then
		refresh()
		menu:set( "alpha", 0 ); menu:animate( { alpha = 1 }, 0.12 )
	end
	menu:set( "visible", on )
end
list:on( "change", function() showChosen() end )
list:on( "use", function() play() end )
playButton:on( "click", function() play() end )
closeButton:on( "click", function() open( false ) end )
window:on( "close", function() open( false ) end )
menu:on( "back", function() open( false ) end )
ent:bind( "tick", function()
	local held = inputs.action( "logs" )
	local pressed = held and not was
	was = held
	if not pressed then return end
	if shown then open( false ) return end
	local state = player:getComponent( "PlayerInputBehavior::State" )
	if state and state.control and not editor.editing() then open( true ) end
end )
