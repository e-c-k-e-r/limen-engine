-- logs every Hit it is sent ("Hit" or "Hit=parameter") in _G.IOLog, and when (the simulation's time) in _G.IOAt, for the tests of the I/O classes to read
-- (scenes/dctest/io, .agents/io_test.py)
local ent = ent
_G.IOLog = _G.IOLog or {}
_G.IOAt = _G.IOAt or {}

ent:inputs{ Hit = { function( msg )
	local line = tostring(msg.input)
	if msg.parameter ~= nil and tostring(msg.parameter) ~= "" then line = line .. "=" .. tostring(msg.parameter) end
	table.insert(_G.IOLog, line)
	table.insert(_G.IOAt, time.current())
end, "what the fixtures send: logged, with its parameter" } }
