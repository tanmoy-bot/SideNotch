# SideNotch

A dark side notch for Windows, written in C++ with plain Win32. No frameworks.

- Media title and play/pause/skip
- Claude desktop prompt box and clickable live view
- Clipboard shelf: last 20 texts and images (left-click copies, right-click deletes)
- Calculator, virtual desktop switching, keep awake, clock, battery
- Settings: side, size, position, open/close delay, opacity, clipboard saving

## Get the exe
GitHub **Actions** tab, latest **build** run, download the **SideNotch** artifact.

Or with Visual Studio Build Tools:

    cmake -B build
    cmake --build build --config Release

## Notes
- Click the notch before typing.
- The shelf is stored **unencrypted** in `%APPDATA%\SideNotch`.
- It does not read Claude chats or usage. Not affiliated with Anthropic or Apple.
