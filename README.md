# Pan 360 – 360° audio direction filter for OBS Studio

Put the sound anywhere around the listener: in front, to the right, behind, to the left, or spinning around.

## How to use it

1. Install the plugin (see below) and restart OBS.
2. Right-click any audio source (mic, game, Teleport, media…) → **Filters** → **+** under *Audio/Video Filters* → **Pan 360 (360° Audio Direction)**.
3. Move the **Direction** slider.

| Setting | What it does |
|---|---|
| Output type | **Headphones (3D binaural)** makes the direction work on normal stereo headphones. **Speakers** pans across all your speakers (5.1 / 7.1 / 4.0 as set in OBS audio settings; on plain stereo it is a left/right pan). |
| Direction | 0° front, 90° right, 180° behind, 270° left. |
| Distance | Far sounds are quieter and duller. |
| Auto spin | Makes the sound circle you. Negative = counter-clockwise. |

The filter turns whatever audio goes into it into one sound source and places it, so put it on one source at a time (for example a separate source per sound you want to steer).

## Control it from a Stream Deck, a script or a web page

The setting names are `angle`, `distance`, `spin` and `mode`. With the built-in obs-websocket (Tools → WebSocket Server Settings) send **SetSourceFilterSettings** with the source name, the filter name you see in OBS and `{"angle": 135}`.

## Install on Windows (easiest: let GitHub build it)

1. Make a free account at github.com, create a new empty repository, and upload everything in this folder to it.
2. Open the **Actions** tab. The build starts by itself (about 10 minutes).
3. When it finishes, open the run and download the **windows-x64** package at the bottom.
4. Unzip it. You get a folder called `obs-pan360`. Copy that folder into `C:\ProgramData\obs-studio\plugins\` (create the `plugins` folder if it's not there). The result should look like `C:\ProgramData\obs-studio\plugins\obs-pan360\bin\64bit\obs-pan360.dll`.
5. Restart OBS.

## Build it yourself

Needs CMake 3.28+ and the platform compiler. Follow the instructions in the official template: https://github.com/obsproject/obs-plugintemplate (the `cmake --preset windows-x64` / `ubuntu-x86_64` / `macos` presets).

## Notes

- Tested: the panning math (unit tests in `test/test_dsp.c`) and a clean compile against the OBS 30 headers on Linux.
- A shader or filter can't remember earlier audio, but this one only needs the current block, so it works live with no delay added.
- OBS tops out at 7.1 output, so this is positional audio, not full Ambisonics.
