# DivaPVSeek

English · [简体中文](README.md)

A [DivaModLoader](https://github.com/blueskythlikesclouds/DivaModLoader) plugin for *Hatsune Miku: Project DIVA Mega Mix+* (PC Steam 1.03): fast-forward, rewind, jump to the start, or scrub the bottom timeline in **Watch PV** mode.

![DivaPVSeek bottom timeline paused target picking screenshot](docs/images/pv-seek-timeline.jpg)

## Installation

1. Install [DivaModLoader](https://github.com/blueskythlikesclouds/DivaModLoader).
2. Download the latest `DivaPVSeek-v*.zip` from [Releases](https://github.com/HYDlink/DivaPVSeek/releases/latest).
3. Extract the `DivaPVSeek` folder into your game's `mods/` directory (confirming `mods/DivaPVSeek/DivaPVSeek.dll` exists).
4. Enable `DivaPVSeek` in your mod manager (or `config.toml`).

**Upgrading from an earlier version?** Close the game, then replace only `DivaPVSeek.dll` and `config.toml` in `mods/DivaPVSeek/`. Keep your existing `settings.ini` to preserve your hotkeys and display preferences.

## Controls

Default hotkeys in **Watch PV** mode (only active when the game window is focused):

| Key | Action |
| --- | --- |
| `Ctrl + Left` | Jump to the previous chapter safe point (press again within 2s of a chapter start to jump further back) |
| `Ctrl + Right` | Jump to the next chapter safe point |
| `Ctrl + Home` | Jump back to the start of the PV (`0:00.0`) |
| `Ctrl + Shift + Left` / `Right` | Jump backward / forward by at least 10 seconds |
| `Ctrl + Up` / `Down` | Manually show / hide the bottom timeline |

### Picking a target while paused
- **Mouse hover wake**: While paused, move your mouse to the bottom timeline area to smoothly reveal the timeline, then click or drag to pick a target. It hides automatically after you move the cursor away while keeping your selected target.
- **Keyboard picking**: Pressing seek hotkeys while paused moves the pink target marker along the bottom timeline and pins it visible.
- Choose **Resume** to automatically jump to the chosen target; move the target back to the current position to cancel.

### Clicking during playback
- Press `Ctrl + Up` to expand the bottom timeline, then click directly on the bar to jump (snaps to the nearest safe anchor by default).

## Configuration (`settings.ini`)

Edit `mods/DivaPVSeek/settings.ini` with any text editor:
- `[keys]`: Customize hotkeys.
- `language`: UI language (`auto` follows the game language, or set `en` / `ja` / `zh-CN`).
- `theme`: UI theme (`pearl` or `classic`).
- `overlay`: Set to `0` to hide the bottom HUD bar and timeline.

## Notes

- **3D PVs** support seeking between scene changes and motion cues, including Edit-style tracks such as PV424. Seeking synchronizes character motion, cameras, and animated props such as the guitar in PV045 “Dear”.
- **Pure 2D video PVs** (no 3D character motions, such as `PV265`) are safely restricted to restart (`0:00.0`) to prevent black screens and audio/video desync caused by native video stream reload.
- Pairs with [DivaDSCTimeline](https://github.com/HYDlink/DivaDSCTimeline) for timeline-linked PV seeking.
- If you encounter issues, please include `mods/DivaPVSeek/DivaPVSeek.log`. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party component licenses.
