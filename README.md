# GTA IV BURNOUT ASSIST PLUGİN

**A lightweight GTA IV ASI plugin for wheelspin-focused burnout launches.**

BurnoutAssist adds a simple, configurable way to get more aggressive launches in *Grand Theft Auto IV*. While the activation combo is held, the plugin helps to produce wheelspin and a harder launch.

## REQUIREMENTS
- GTA IV Complete Edition, GTAIV.exe version 1.2.0.59
- An ASI loader (for example Ultimate ASI Loader)

## INSTALLATION
Copy `BurnoutAssist.asi` to the folder your ASI loader loads plugins from.
*BurnoutAssist.ini* is created next to it on first launch.

## USAGE
The plugin adds a **"Burnout Assist"** entry to the Controls menu. Its default key
is R. Hold that key together with the throttle. Release it and press it again
for another burnout.

> **SETTINGS** (`BurnoutAssist.ini` — restart the game after changing)

| Setting | Default | Options | Notes |
| :--- | :---: | :--- | :--- |
| `Enable` | `1` | `0` = Off, `1` = On | Enables or disables the assist. |
| `AllGears` | `0` | `0` = First gear only<br>`1` = All forward gears | Applied again on each upshift. In higher gears the tyres usually hold, so you mostly hear a short rev. |

## KNOWN ISSUE - DISABLE THE PLUGIN INSTEAD OF DELETING IT
The **"Burnout Assist"** entry is a control row that the game normally keeps hidden. The key you bind to it stays in your settings after the plugin is removed. If you then give that key back to another action (for example **Left Shift** to "Lean Forward"), the hidden row becomes empty. The game treats it as a **critical control** and **will not save your control settings**, and you cannot see which row is missing.

To turn the mod off, set **`Enable=0`**. The menu entry stays visible.

If you want to delete the plugin, **do this first**:
1. Set "Burnout Assist" back to **R**.
1. Restore your other keys (for example "Lean Forward" = **Left Shift**).
1. **Save the settings** and exit the game.
1. Delete `BurnoutAssist.asi` and `BurnoutAssist.ini`.

Already deleted it and **cannot save your controls**? Put the plugin back, follow the steps above, then delete it again.
