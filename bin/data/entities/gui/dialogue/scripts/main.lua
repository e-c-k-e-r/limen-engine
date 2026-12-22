-- a line said to the player (`menu:Open` { name = "dialogue", metadata = { dialogue = { name, text, speed } } }): its text typed out a character at a time; E (what is bound to +use: a pad's as its binding set has it), Enter shows all of it, then closes it
local ent = ent
local said = ent:properties( "dialogue", {
	name = { "", "who says it" },
	text = { "", "what is said" },
	speed = { 0.0125, "seconds a character", min = 0 },
} )
local text, name, hint = ent:panel( "text" ), ent:panel( "name" ), ent:panel( "hint" )
local length = string.len( said.text or "" )
text:set( "text", said.text or "" )
name:set( "text", said.name or "" )
ent:panel( "tag" ):set( "visible", ( said.name or "" ) ~= "" )

local dialogue = ent:panel()
dialogue:set( "alpha", 0 )
dialogue:animate( { alpha = 1 }, 0.25 )

local speed = said.speed or 0.0125
local shown, since, held, closing = 0, 0, true, false
local function close()
	if closing then return end
	closing = true
	dialogue:animate( { alpha = 0 }, 0.25, "smooth", function() entities.destroy( ent ) end )
end
ent:bind( "tick", function()
	local pressed = inputs.action( "use" ) or inputs.key( "Enter" )
	local now = pressed and not held
	held = pressed
	if shown < length then
		since = since + time.delta()
		while since >= speed and shown < length do since = since - speed; shown = shown + 1 end
		if now then shown = length end
		text:set( "reveal", shown )
		hint:set( "visible", shown >= length )
	elseif now then close() end
end )
