-- the settings menu: a row for each setting main.json's tabs name (and the rest in Advanced), its control made by what the setting may be; a change is the setting's at once, or waits for Apply when it makes the renderer again
-- Graphics' Quality sets a preset's settings (configs/presets.json); Controls lists the actions with their keys (input.binds.<key>, a pad's in its binding set: a click, then the key); Defaults puts the tab's back
local ent = ent
local spec = ent:properties( "settings", {
	display = { nil, "the Display tab's rows: each a setting by its name, its label, its choices (or a preset)", kind = "json" },
	graphics = { nil, "the Graphics tab's rows", kind = "json" },
	audio = { nil, "the Audio tab's rows", kind = "json" },
	controls = { nil, "the Controls tab's rows", kind = "json" },
	keys = { nil, "the actions Controls lists with their keys: each { action, label }", kind = "json" },
	interface = { nil, "the Interface tab's rows", kind = "json" },
	advanced = { nil, "the Advanced tab's rows (the rest follow, by name)", kind = "json" },
} )
local menu, window, tabs = ent:panel(), ent:panel( "window" ), ent:panel( "tabs" )
local apply, note = ent:panel( "apply" ), ent:panel( "note" )
local pages = { "display", "graphics", "audio", "controls", "interface", "advanced" }

local declared = {}
for _, setting in ipairs( settings.declared() ) do declared[setting.name] = setting end
local drawing = settings.get( "engine.renderer" )
local waiting, waits = {}, 0 -- what Apply sets
local dirty = {} -- pages to make again (not from within one of their own handlers)
local listening = nil -- { action, fresh }: a key is waited for (not the one that clicked)
local rowsOn = {} -- each page's settings (what Defaults puts back)

local function same( a, b )
	if type( a ) ~= type( b ) then return false end
	if type( a ) == "number" then return math.abs( a - b ) < 1e-6 end
	if type( a ) ~= "table" then return a == b end
	if #a ~= #b then return false end
	for i = 1, #a do if not same( a[i], b[i] ) then return false end end
	return true
end
local function describe( value )
	if type( value ) == "boolean" then return value and "On" or "Off" end
	if type( value ) == "table" then
		local parts = {}
		for i = 1, #value do parts[i] = tostring( value[i] ) end
		return table.concat( parts, " x " )
	end
	if type( value ) == "number" and value == math.floor( value ) then return string.format( "%d", value ) end
	return tostring( value )
end
local function tell( text ) note:set( "text", text or "" ) end
local function waited()
	apply:set( "enabled", waits > 0 )
	tell( waits > 0 and "Apply makes the renderer again" or "" )
end
local function shownFor( setting ) return setting and ( setting.backend == "" or setting.backend == drawing ) end
local function current( name ) if waiting[name] ~= nil then return waiting[name] end return settings.get( name ) end
local function staged( setting ) return setting.apply == "renderer" or setting.apply == "launch" end
local function change( setting, value )
	if staged( setting ) then
		if waiting[setting.name] == nil then waits = waits + 1 end
		waiting[setting.name] = value
		if same( value, settings.get( setting.name ) ) then waiting[setting.name] = nil; waits = waits - 1 end
		waited()
		return
	end
	local why = settings.set( setting.name, value )
	tell( why ~= "" and why or "" )
end

-- a row's line: its label, then its control
local function line( page, label, tooltip )
	local panel = page:add( { kind = "panel", dock = "top", height = 30, margin = { 0, 0, 12, 6 } } ) -- (clear of the scroll bar)
	panel:add( { kind = "label", text = label, tooltip = tooltip, dock = "left", width = "42%" } )
	return panel
end
local function dropdown( panel, items, chosen, picked )
	local texts = {}
	for i, item in ipairs( items ) do texts[i] = item.text end
	local control = panel:add( { kind = "dropdown", items = texts, chosen = chosen, dock = "fill" } )
	control:on( "change", function( self, e ) local item = items[( e.value or -1 ) + 1]; if item then picked( item ) end end )
end

-- a preset: the first whose settings all hold (what waits for Apply counted), else Custom
local function presetRow( page, entry )
	local presets = settings.get( "presets." .. entry.preset ) or {}
	local items, chosen, any = {}, -1, false
	for i, preset in ipairs( presets ) do
		local holds = true
		for name, value in pairs( preset.settings or {} ) do
			if shownFor( declared[name] ) then any = true; table.insert( rowsOn[page:get( "name" )], name ) end
			if not same( current( name ), value ) then holds = false end
		end
		items[i] = { text = preset.name, value = preset }
		if holds and chosen < 0 then chosen = i - 1 end
	end
	if not any then return end -- (none of it is the drawing renderer's)
	if chosen < 0 then table.insert( items, { text = "Custom", value = nil } ); chosen = #items - 1 end
	dropdown( line( page, entry.label or entry.preset, "sets the settings below" ), items, chosen, function( item )
		if not item.value then return end
		for name, value in pairs( item.value.settings or {} ) do if declared[name] then change( declared[name], value ) end end
		dirty[page:get( "name" )] = true
	end )
end

-- a setting's row
local shown = {}
local function row( page, entry )
	if entry.preset then return presetRow( page, entry ) end
	local setting = declared[entry.name]
	if not shownFor( setting ) then return end
	shown[entry.name] = true
	table.insert( rowsOn[page:get( "name" )], entry.name )
	local panel = line( page, ( entry.label or entry.name ) .. ( staged( setting ) and " *" or "" ), setting.description )
	local value = current( entry.name )
	local values = entry.choices or setting.values
	if entry.skins then
		values = {}
		for _, file in ipairs( vfs.list( "data://skins/", "json" ) ) do table.insert( values, string.match( file, "([^/]+)%.json$" ) ) end
	end
	local range = ( entry.min and entry.max ) and { min = entry.min, max = entry.max } or ( type( setting.values ) == "table" and setting.values.max and setting.values )
	local page = page:get( "name" )

	if type( value ) == "boolean" and not entry.choices then
		local box = panel:add( { kind = "checkbox", text = "", checked = value, dock = "fill" } )
		box:on( "change", function( self, e ) change( setting, e.value ); if page == "graphics" then dirty[page] = true end end )
	elseif range then
		local at = entry.both and type( value ) == "table" and value[1] or value
		local slider = panel:add( { kind = "slider", text = "", min = range.min, max = range.max, value = tonumber( at ) or range.min, decimals = entry.decimals or 2, dock = "fill" } )
		local places = 10 ^ ( entry.decimals or 2 ) -- (what is set is what it shows)
		slider:on( "change", function( self, e )
			local v = math.floor( e.value * places + 0.5 ) / places
			change( setting, entry.both and { v, v } or v )
		end )
	elseif type( values ) == "table" and #values > 0 then
		local items, chosen = {}, -1
		for i, choice in ipairs( values ) do
			local v = ( type( choice ) == "table" and choice.value ~= nil ) and choice.value or choice
			items[i] = { text = ( type( choice ) == "table" and choice.text ) or describe( v ), value = v }
			if same( v, value ) then chosen = i - 1 end
		end
		if chosen < 0 and value ~= nil then table.insert( items, { text = describe( value ), value = value } ); chosen = #items - 1 end
		dropdown( panel, items, chosen, function( item ) change( setting, item.value ); if page == "graphics" then dirty[page] = true end end )
	else
		local field = panel:add( { kind = "entry", text = value ~= nil and describe( value ) or "", hint = "unset", dock = "fill" } )
		field:on( "change", function( self, e )
			local text = e.value or ""
			change( setting, tonumber( text ) or ( text == "true" ) or ( text ~= "false" and text ) or false )
		end )
	end
end

-- the keys: each action's (a controller's after them, as their buttons are called: pad.south "A"), bound by a key pressed (a pad's in the binding set in use)
local function isPad( key ) return string.find( key, ".", 1, true ) ~= nil end -- (pad.south, right_hand.a)
local function commandsOf( line ) local list = {} for command in string.gmatch( line or "", "[^;]+" ) do local c = command:match( "^%s*(.-)%s*$" ); if c ~= "" then table.insert( list, c ) end end return list end
local function keysOf( action )
	local keys, pads = {}, {}
	for key, line in pairs( inputs.binds() ) do
		for _, command in ipairs( commandsOf( line ) ) do if command == "+" .. action then table.insert( isPad( key ) and pads or keys, key ) end end
	end
	table.sort( keys ); table.sort( pads )
	return keys, pads
end
local function unbindFrom( action, pads )
	for key, line in pairs( inputs.binds() ) do
		if pads or not isPad( key ) then
			local kept, had = {}, false
			for _, command in ipairs( commandsOf( line ) ) do if command == "+" .. action then had = true else table.insert( kept, command ) end end
			if had then settings.set( inputs.setting( key ), table.concat( kept, "; " ) ) end
		end
	end
end
local function keyRows( page )
	if #( spec.keys or {} ) == 0 then return end
	page:add( { kind = "label", text = "Keys", dock = "top", height = 30, margin = { 0, 10, 0, 4 }, textColor = { 1, 0.749, 0.368, 1 } } )
	for _, entry in ipairs( spec.keys ) do
		local keys, pads = keysOf( entry.action )
		local text = #keys > 0 and table.concat( keys, ", " ) or "(none)"
		for i, key in ipairs( pads ) do pads[i] = inputs.label( key ) end
		if #pads > 0 then text = text .. "   " .. table.concat( pads, ", " ) end
		if listening and listening.action == entry.action then text = "Press a key (Escape: leave it, BackSpace: none)" end
		local button = line( page, entry.label or entry.action, "+" .. entry.action ):add( { kind = "button", text = text, dock = "fill", textAlign = "left" } )
		button:on( "click", function()
			if listening then return end
			listening = { action = entry.action, fresh = true }
			inputs.listen( true )
			dirty.controls = true
		end )
	end
end

local function build( name )
	local page = ent:panel( name )
	for _, child in ipairs( page:children() ) do child:remove() end
	rowsOn[name] = {}
	for _, entry in ipairs( spec[name] or {} ) do row( page, entry ) end
	if name == "controls" then keyRows( page ) end
	if name == "advanced" then -- (the rest, by name)
		local rest = {}
		for n, _ in pairs( declared ) do if not shown[n] then table.insert( rest, n ) end end
		table.sort( rest )
		for _, n in ipairs( rest ) do row( page, { name = n } ) end
	end
end
for _, name in ipairs( pages ) do if name ~= "advanced" then build( name ) end end
build( "advanced" ) -- (last: what the others did not show)

ent:bind( "tick", function()
	if listening and listening.fresh then listening.fresh = false
	elseif listening then
		local key = inputs.pressed()
		if key ~= "" then
			if key == "BackSpace" then unbindFrom( listening.action, false )
			elseif key ~= "Escape" then
				unbindFrom( listening.action, isPad( key ) ) -- (a key takes the place of its keys; a pad's button of the pad's)
				settings.set( inputs.setting( key ), "+" .. listening.action )
			end
			listening = nil
			inputs.listen( false )
			dirty.controls = true
		end
	end
	for name, _ in pairs( dirty ) do build( name ) end
	dirty = {}
end )

apply:on( "click", function()
	for name, value in pairs( waiting ) do
		local why = settings.set( name, value )
		if why ~= "" then tell( why ) end
	end
	waiting, waits = {}, 0
	waited()
end )

-- Defaults: the tab's settings (and in Controls the keys) back to what they ship as; what makes the renderer again waits for Apply
ent:panel( "defaults" ):on( "click", function()
	local name = pages[( tabs:get( "active" ) or 0 ) + 1]
	for _, n in ipairs( rowsOn[name] or {} ) do
		local setting, fallback = declared[n], settings.fallback( n )
		if setting and fallback ~= nil then -- (none ships for the renderer: the one built in is chosen)
			if staged( setting ) then change( setting, fallback ) elseif settings.changed( n ) then settings.reset( n ) end
		end
	end
	if name == "controls" then
		for key, _ in pairs( inputs.binds() ) do if settings.changed( inputs.setting( key ) ) then settings.reset( inputs.setting( key ) ) end end
	end
	dirty[name] = true
end )

-- opened: faded in; closed: faded out, then gone (what waits for Apply is let go)
menu:set( "alpha", 0 )
menu:animate( { alpha = 1 }, 0.2 )
local closing = false
local function close()
	if closing then return end
	closing = true
	if listening then listening = nil; inputs.listen( false ) end
	menu:animate( { alpha = 0 }, 0.2, "smooth", function() entities.destroy( ent ) end )
end
menu:on( "back", function() close() end )
window:on( "close", function() close() end )
ent:panel( "close" ):on( "click", function() close() end )
