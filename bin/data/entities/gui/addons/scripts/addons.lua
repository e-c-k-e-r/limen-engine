-- the add-on manager: its rows are addon.list()'s (name, kind, state, icon), Enable/Disable toggles the chosen addon, Load/Reload loads it
-- again, Unload closes its library or calls its script's cleanup; Escape, Close or its close box shut it
local ent = ent
local menu, window, list = ent:panel(), ent:panel( "window" ), ent:panel( "list" )
local toggle, unload, reload, closeButton = ent:panel( "toggle" ), ent:panel( "unload" ), ent:panel( "reload" ), ent:panel( "close" )
local note, details = ent:panel( "note" ), ent:panel( "details" )
local entries = {}

local function kindLabel( e )
	local kind = e.kind or ""
	if kind == "native" then return "Library" end
	if kind == "lua" then return "Script" end
	if kind == "content" then return "Content" end
	return "?"
end

local function stateLabel( e )
	if e.kind == "content" then return "Mounted" end
	if e.status == "error" then return "Error" end
	if e.loaded and e.enabled then return "Enabled" end
	if e.loaded then return "Disabled" end
	return "Not loaded"
end

local function selected()
	local chosen = list:get( "chosen" ) or -1
	if chosen < 0 then return nil end
	local value = list:get( "value" ) or 0
	return entries[value]
end

local function shown()
	local e = selected()
	local content = e and e.kind == "content"
	toggle:set( "text", e and e.loaded and e.enabled and "Disable" or "Enable" )
	toggle:set( "enabled", e ~= nil and not content )
	unload:set( "enabled", e ~= nil and e.loaded and not content )
	reload:set( "text", e and e.loaded and "Reload" or "Load" )
	reload:set( "enabled", e ~= nil and not content )

	local parts = {}
	if e then
		if e.url and e.url ~= "" then parts[#parts + 1] = e.url end
		if e.description and e.description ~= "" then parts[#parts + 1] = e.description end
		if e.version and e.version ~= "" then parts[#parts + 1] = "v" .. e.version end
		if e.author and e.author ~= "" then parts[#parts + 1] = "by " .. e.author end
		if e.why and e.why ~= "" then parts[#parts + 1] = "why: " .. e.why end
		if #parts == 0 then parts[1] = e.name or "" end
	else
		parts[1] = #entries == 0 and "No add-ons found" or "Choose an addon"
	end
	details:set( "text", table.concat( parts, "  " ) )
end

local function refresh( keepName )
	entries = addon.list()
	local items, chosen = {}, -1
	for i, e in ipairs( entries ) do
		local icon = e.icon or ""
		items[i] = { cells = { e.name or "", kindLabel( e ), stateLabel( e ) }, value = i, icon = icon, height = icon ~= "" and 56 or nil }
		if keepName and e.name == keepName then chosen = i - 1 end
	end
	list:set( "items", items )
	if chosen < 0 and #entries > 0 then chosen = 0 end
	list:set( "chosen", chosen )
	shown()
end

local function report( ok, name, action )
	local why = ok and "" or addon.refused()
	note:set( "text", ok and ( action .. " " .. name ) or ( "Could not " .. action .. " " .. name .. ( why ~= "" and ( ": " .. why ) or "" ) ) )
end

list:on( "change", function() shown() end )
toggle:on( "click", function()
	local e = selected()
	if not e or e.kind == "content" then return end
	if e.loaded and e.enabled then report( addon.disable( e.name ), e.name, "disable" )
	else report( addon.enable( e.name ), e.name, "enable" ) end
	refresh( e.name )
end )
reload:on( "click", function()
	local e = selected()
	if not e or e.kind == "content" then return end
	report( addon.reload( e.name ), e.name, "reload" )
	refresh( e.name )
end )
unload:on( "click", function()
	local e = selected()
	if not e or e.kind == "content" or not e.loaded then return end
	report( addon.unload( e.name ), e.name, "unload" )
	refresh( e.name )
end )

addon.refresh()
refresh()

menu:set( "alpha", 0 )
menu:animate( { alpha = 1 }, 0.2 )
local closing = false
local function close()
	if closing then return end
	closing = true
	menu:animate( { alpha = 0 }, 0.2, "smooth", function() entities.destroy( ent ) end )
end
menu:on( "back", close )
window:on( "close", close )
closeButton:on( "click", close )
