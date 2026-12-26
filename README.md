# Snowfall

Snow on the streets, the roofs and the plants, a grey sky, and flakes coming down. Turn it on and it builds up. Turn it off and it melts, and everything is as it was.

This is a mod for Windows. The snow is drawn by the mod itself, on your own copy of the game. The program you start the game with is not changed.

- White ground that grows with the amount: soft patches at first, closed at 100 percent.
- Bare ground under roofs, a loose edge where a roof ends, less snow under trees.
- Steep walls stay free, grass and bushes turn white in clumps.
- Falling flakes: light, heavy or blizzard, as many and as big as you like. They are drawn on every picture you see, after upscaling and frame generation, so neither can smear them.
- A small menu, and a settings file with an explanation for each line.

## What you need

- A PC build that runs the game on Windows and that already loads mods through **ViceHook** (a file named `ViceHook.dll` in a folder named `mods`). If you use a mod menu, you most likely have it.
- Game version 1794606036. Other versions: the mod says so on screen and stays off.
- A graphics card with Shader Model 6.6, which every card that runs the game has.

Snowfall does not include ViceHook. It was tested with version 0.3.2.

## Install

1. Close the game.
2. Download `Snowfall-Windows-v1.0.2.zip` from the [releases page](https://github.com/PidgeonLover69/snowfall-mod/releases/latest).
3. Open the zip and copy `Snowfall.asi` into your `mods` folder, next to `ViceHook.dll`.
4. Start the game. It begins to snow a few seconds after you are in the world. The first time, a line at the top says which button opens the menu.

More help, also for "nothing happens": [INSTALL.md](INSTALL.md).

## The menu

Press **Page Down**, or hold **LB** and press **D-pad left** right after it. Both can be changed: in the menu under *Buttons*.

| Row | What it does |
|---|---|
| Snow | On or off. Off: it melts, then everything is as it was. |
| Amount | 5 to 100 percent. |
| Builds Up and Melts in | Seconds from bare ground to full snow and back. 0: at once. |
| Falling Flakes | None, by amount, light, heavy, blizzard. |
| How Many Flakes, How Big | In percent. |
| Grey Sky | Clouds close while snow lies. Off: the weather stays as it is. |
| Buttons | Change the button that opens the menu, or bring the first one back. |

On PlayStation controllers LB is L1 and View is Create (Share).

The same settings are in `mods\Snowfall\Snowfall.ini`. The mod creates the file at the first start and reads it again whenever you save it, also while you play. If a line cannot be read, the normal value is used and the screen says so. Delete the file to start over.

## Remove it

Close the game, then delete `Snowfall.asi` and the folder `Snowfall` from your `mods` folder. Nothing else was changed.

## Tested with

| PC build | Result |
|---|---|
| vodka 0.7.7, the official Windows release, unchanged | Works: ground, roofs, flakes, day and night, 1440p to 4K with DLSS, switched on and off ten times |
| A build based on LarpCity | Works: ground, roofs, flakes, day and night, on foot and in a car, with frame generation too; 20 minutes without an error, switched on and off ten times |

Both on Windows 11 with a GeForce RTX 4090, driver 617.42, and ViceHook 0.3.2 built from its source. Other builds that load ViceHook may work, but nobody has tried them yet. AMD and Intel cards and changing the resolution while you play are not tested. Before it draws anything, the mod checks on the graphics card that it reads the right things. If they do not match, it says so and stays off.

Snowfall 1.0.2 and Dragon Mode 1.0.4 were also tested together on that card, with vodka 0.7.7: change, flight, fire, landing, snow off and on, in both loading orders and with all mods loaded again while playing. These were short runs of a few minutes, by day, without frame generation.

What it costs on that card: about 0.2 to 0.3 milliseconds a picture for the snow on the ground and 0.1 for the flakes.

## Known faults

- With Dragon Mode: use Snowfall 1.0.2 and Dragon Mode 1.0.4 or newer together, not older ones. In a test with early versions of both, the graphics card stopped and the game closed. Other mods that draw into the picture themselves have not been tried.
- Snow also lies on the dragon of that mod, so in flight his back and wings are white from above.
- Cars and people stay without snow, and nothing leaves tracks.
- Roofs are known for about 20 metres around the camera. Further away snow can lie under them. The small roofs of bus stops are not known at all.
- With HDR and an interface that the build shows as a picture of its own, flakes can lie over the interface.
- If the mod is loaded while you play and not at the start, flakes can lie over an interface that is a picture of its own, and with HDR they can have the wrong brightness. A new start of the game cures both.
- Flakes are drawn last, so they can also lie over the numbers a build shows for its speed.
- If you choose View for the menu, the map needs View twice.
- A quick press of LB may draw your weapon before the menu opens.

## When something fails

[Open an issue](https://github.com/PidgeonLover69/snowfall-mod/issues) and attach `mods\Snowfall\Snowfall.log`. It only says what the mod did. Please also say:

- which PC build you use and its version,
- your graphics card and driver version,
- what you did just before, and a picture if it looks wrong.

The screen says "Snowfall was loaded too late"? Close the game and start it again. The mod has to be in the `mods` folder before the game starts.

If the game does not start at all, take `Snowfall.asi` out of the `mods` folder and try again. If it starts then, please tell us.

## Make your own mod

The [modding guide](https://github.com/PidgeonLover69/modding-guide) shows step by step how to make your own mods. It starts from nothing and has nine small example mods.

## Build it yourself

Install the Visual Studio 2022 C++ tools and a Windows SDK (10.0.26100 or newer, for its shader compilers), then run `build.bat`. The result is `build\Snowfall.asi`, and `pack.ps1` makes the zip from it. `tests\run.bat` checks the drawing without the game and without a graphics card.

## Licence and credits

Copyright (c) 2026 PidgeonLover. Snowfall is free software under the GNU General Public License 3.0, see [LICENSE](LICENSE). Third-party material is listed in [CREDITS.md](CREDITS.md).

Snowfall is made by a fan. It contains nothing from the game and is not connected to its makers.
