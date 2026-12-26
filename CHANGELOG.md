# Changelog

## 1.0.3

- Fixed: when a build or another loader brought the mod in at the very start of the game, before ViceHook knew the game, the mod took it for an unknown version and stayed off. It now waits and starts when the game is known.
- Fixed: with a ViceHook older than 0.6.0 the menu could not be opened with LB held first, and the D-pad, A and B did nothing in it.
- When the mod is loaded late, the falling flakes ask the picture's own way to the screen where to draw, instead of looking for it.

## 1.0.2

- Works together with Dragon Mode, from version 1.0.4 of that mod on. The warning is gone.
- Fixed: when another mod had come first and both were loaded late, the mod could not find the game's graphics and said that it was loaded too late.

## 1.0.1

- Fixed: at some starts the mod was loaded a moment after the game had set up its graphics, and said "snow cannot be drawn on this setup". It now finds the graphics that are already there. This also helps when it is loaded while you play.
- Fixed: when ViceHook loaded all mods again while you play, Snowfall no longer worked until the next start of the game.
- When the graphics cannot be found it says so: "Snowfall was loaded too late. Close the game and start it again."
- The log names the graphics card, its driver, the program and the version of ViceHook.

## 1.0.0

First public version, for Windows.

- Snow on ground, roofs and plants that builds up and melts with the amount.
- No snow under roofs, soft patches at low amounts, a grey sky while it lies.
- Falling flakes: light, heavy, blizzard, with rate and size.
- A small menu whose button you can change, and one commented file that is read again while you play.
- The snow is drawn by the mod itself. The program you start the game with stays as it is.
