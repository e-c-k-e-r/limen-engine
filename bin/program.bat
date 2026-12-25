set /p arch=<.\exe\default\arch
set /p cc=<.\exe\default\cc
set renderer=
set /p renderer=<.\exe\default\renderer
set _NO_DEBUG_HEAP=1
rem as program.sh: the binary with every renderer built in is told which to use; a build of one renderer alone is named for it, and its libraries are its own
set name=.\exe\program.%arch%.%cc%
set libs=%CD%\exe\lib\%arch%\%cc%\
set args=
if exist %name%.exe (
	if defined renderer set "args=--renderer %renderer%"
) else (
	set "name=%name%.%renderer%"
	set "libs=%CD%\exe\lib\%arch%\%cc%\%renderer%\;%libs%"
)
set PATH=%CD%\exe\lib\%arch%\;%libs%;%PATH%
%name%.exe %args% %*
