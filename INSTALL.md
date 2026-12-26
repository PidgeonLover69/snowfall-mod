# Installing Snowfall on Windows

## Step by step

1. **Download** `Snowfall-Windows-v1.0.2.zip` from https://github.com/PidgeonLover69/snowfall-mod/releases/latest.
2. **Close the game.**
3. **Find your `mods` folder.** It is the folder with `ViceHook.dll` in it. Where it is depends on the PC build you use:
   - usually it is beside the program that starts the game, or one folder above it;
   - some builds keep it under your user profile: press Windows + R, type `%LOCALAPPDATA%` and look for the folder with the name of your build.
   - Not found? Search the folder of your build for `ViceHook.dll`.
4. **Open the zip** and copy `Snowfall.asi` into the `mods` folder. It has to look like this:

   ```
   mods
     ViceHook.dll
     Snowfall.asi
   ```
5. **Start the game** and load into the world. A few seconds later a line on the screen says which button opens the menu, and it begins to snow.

Other mods can stay where they are. If you use Dragon Mode too, it has to be version 1.0.4 or newer. Other mods that draw into the picture themselves have not been tried.

## No ViceHook yet?

Snowfall needs ViceHook, and ViceHook needs a small loader file for your build. Both come with the mod menus made for these builds; follow the install steps of your build or menu first and check that its menu opens. Take ViceHook only from the project you trust, never from a re-upload.

## Change the menu button

**In the game**

1. Open the menu (**Page Down**, or hold **LB** and press **D-pad left** right after it).
2. Go to **Buttons**. The first rows are *Menu Key* and *Menu Controller Buttons*.
3. Select a row, then press the new key, or hold the new controller buttons together for a moment.

It works at once and is saved. Escape or B alone leaves it as it was. *Reset to Default* brings the first buttons back. Keys you need for playing are refused; with keys that other mods often use you get a warning.

**In the file**

Open `mods\Snowfall\Snowfall.ini` with Notepad. The buttons are at the top:

```
menu_key = Page Up
menu_pad = LS + RS
```

Save, and it counts at once, also while you play.

## Updating

Close the game and copy the new `Snowfall.asi` over the old one. Your settings stay.

## Removing

Close the game and delete `Snowfall.asi` and the folder `Snowfall`.

## If something is wrong

| What you see | What to do |
|---|---|
| No line about Snowfall at all | ViceHook is not running. Is there a new `ViceHook.log` in the `mods` folder? If not, set up ViceHook first. If there is one, is `Snowfall.asi` really beside `ViceHook.dll`? |
| "This version of the game is not supported" | The mod knows one version of the game and stays off with any other. |
| "This build already has snow of its own" | Some PC builds bring snow themselves. Switch theirs off, or use theirs. |
| "Snowfall was loaded too late" | Close the game and start it again. The mod has to be in the `mods` folder before the game starts. |
| "Snow cannot be drawn on this setup" | Your build works in a way the mod does not know. It stays off so that nothing breaks. Please [send the log](https://github.com/PidgeonLover69/snowfall-mod/issues). |
| Snow on the ground, but no flakes | Open the menu: the row *Falling Flakes* says why. |
| The menu button does something else too | Change it, see above. |
| The weapon wheel opens instead | Press D-pad left right after LB, or choose other buttons. |
| You chose View, and the map no longer opens | View belongs to the menu then. Press it twice for the map. |

The log is `mods\Snowfall\Snowfall.log`. It is written anew at every start.
