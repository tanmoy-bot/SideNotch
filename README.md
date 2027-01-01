# SideNotch

[![build](https://github.com/tanmoy-bot/SideNotch/actions/workflows/build.yml/badge.svg)](https://github.com/tanmoy-bot/SideNotch/actions/workflows/build.yml)

A Dynamic Island for the side of your Windows screen. Written in C++ with Win32 and GDI+: no Electron, no frameworks, no network calls.

## Features

**Live activities**
- Album art, track title and an equalizer driven by your PC's sound
- Glowing rim while music plays
- The island pops open for new songs, volume changes and charger plug or unplug

**Tools**

| Tool | What it does |
| --- | --- |
| Media | Play, pause, skip, volume |
| Claude | Send a prompt to Claude Desktop, with a clickable live view |
| Shelf | Last 20 copied texts and images. Click to copy, right-click to delete |
| Drop | Park up to 8 files, then drag them into other apps |
| Calc | Keypad and keyboard calculator |
| Timer | 1, 5 or 25 minute countdown |
| Colour | Copies the hex code of the pixel under your cursor after 3 seconds |
| Pin | Keeps your last used window on top |
| Shortcuts | Snip, Downloads, keep awake, lock, mute, emoji, switch virtual desktop |

The home screen also shows time, date, battery, CPU and RAM.

## Requirements
- Windows 10 (version 1809 or later) or Windows 11
- Claude Desktop, only for the Claude tool

## Install
1. Download `SideNotch.exe` from **Releases**, or from the latest run under **Actions** (needs a GitHub login).
2. Double-click it. The app is unsigned, so Windows may warn you: choose **More info**, then **Run anyway**.

**Start with Windows:** press `Win+R`, enter `shell:startup`, and put a shortcut to `SideNotch.exe` there.

## Build from source
Install [Visual Studio 2022 Build Tools](https://visualstudio.microsoft.com/downloads/) with the **Desktop development with C++** workload (includes the Windows SDK and CMake). Then, in **Developer PowerShell for VS 2022**:

```powershell
git clone https://github.com/tanmoy-bot/SideNotch.git
cd SideNotch
cmake -B build -A x64
cmake --build build --config Release
.\build\Release\SideNotch.exe
```

Build in **Release**. Debug builds may stop on an assertion in the media calls.

## Using it
- Hover over the capsule to open it; move away to close it.
- Click inside the island before typing.
- Drag files onto the capsule to add them to **Drop**. The list clears when you quit.
- Quit from **Settings → Quit**.

## Settings
Change these in the app. They are saved in `%APPDATA%\SideNotch\settings.ini`.

| Setting | Range | Default |
| --- | --- | --- |
| Left side | 0 or 1 | 0 (right) |
| Width | 14–60 | 36 |
| Height | 60–300 | 140 |
| Position % (from top) | 0–90 | 40 |
| Open delay (ms) | 10–1500 | 200 |
| Close delay (ms) | 100–3000 | 600 |
| Opacity when closed | 80–255 | 245 |
| Save clipboard | 0 or 1 | 1 |

## Privacy
- Copied text and images are stored **unencrypted** in `%APPDATA%\SideNotch`. Turn **Save clipboard** off before handling sensitive data.
- Content that password managers mark as private is skipped.
- The Claude tool pastes your prompt, presses Enter and replays clicks in the Claude window. It cannot read your chats or usage.

## Troubleshooting

| Problem | Fix |
| --- | --- |
| Notch looks wrong or is hard to hit | Quit, delete `settings.ini`, start again |
| "Open the Claude desktop window first" | Open Claude Desktop's window, not just the tray icon |
| Prompt lands nowhere | Click Claude's message box once, then retry |
| Cannot drag files in | Do not run SideNotch as administrator |
| No album art | Some players do not share it with Windows |

**Uninstall:** quit, then delete the exe, the startup shortcut and `%APPDATA%\SideNotch`.

## Contributing
Everything is in `src/main.cpp`.

| Function | Role |
| --- | --- |
| `draw` | All screens |
| `btn` | Glossy button with hover effect |
| `place`, `step`, `tick` | Size and spring animation |
| `watch` | Volume and charger popups |
| `capture`, `shelf` | Clipboard history |
| `proc` | Window messages |

- **Add a shortcut:** add an entry to `items[]` in `draw` and raise the loop count.
- **Add a screen:** pick the next `tab` number, add its title to `titles[]` and its height to `hs[]`.

Fork, create a branch, check that the build passes, then open a pull request. Bug reports should include your Windows version and steps to reproduce.

## License
[MIT](LICENSE). Not affiliated with Anthropic or Apple.
