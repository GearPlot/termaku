# ![icon](https://raw.githubusercontent.com/GearPlot/termaku/refs/heads/main/screenshots/icon.png) Termaku

**A native desktop terminal application for Haiku OS with a two-way syncing file browser and customizable quick-action macro buttons.**

Termaku combines a real PTY-backed VT100/xterm-256color terminal emulator with an integrated native Haiku file browser and a programmable 7×3 command deck—built directly with the native Haiku C++ APIs (`libbe`, `libbsd`, and `libtranslation`).

![App Screenshot](https://raw.githubusercontent.com/GearPlot/termaku/refs/heads/main/screenshots/termaku_01.png)

---

## ✨ Features

### Native VT100 / xterm-256color Terminal
- **Real PTY + `/bin/bash` Integration:** Non-blocking background reader thread with clean `TIOCSWINSZ` resize handling for full-screen CLI applications (`nano`, `top`, `less`, `vim`, `mc`).
- **Rich Text & Color Support:** UTF-8 rendering, 16 ANSI colors, 256-color palette, and 24-bit truecolor (`COLORTERM=truecolor`), plus bold, dim, underline, and inverse attributes.
- **Scrollback & Selection:** Configurable scrollback buffer, mouse-wheel and `Shift+PageUp`/`Shift+PageDown` scrolling, drag selection, double-click word selection, triple-click line selection, and right-click paste.
- **Multi-Window Support:** Open additional terminal windows starting in your current working directory (`MENU → New Window`).

### Two-Way File Browser Synchronization
- **Browser → Terminal:**
  - Double-click any **directory** in the left pane to safely `cd` into it in the shell (with full single-quote escaping for spaces and special characters).
  - Double-click any **file** to open it with its preferred Haiku application via `BRoster::Launch` / `/bin/open`.
  - Toolbar **`~/`** and **`..`** buttons jump to your home or parent directory in both panes.
- **Terminal → Browser:**
  - Built-in `PROMPT_COMMAND` shell integration emits `OSC 7` directory notifications and saves live commands (`history -a`), automatically keeping the file browser and window title synchronized as you navigate in bash.
- **Tracker Integration:** Open the active working directory directly in Haiku Tracker via **`MENU → Open Current Folder in Tracker`**.

### Quick-Action Command Deck & Dynamic Bash History
- **Row 1:** `pkgman update`, `pkgman full-sync`, and a dynamic **`BASH HISTORY`** dropdown populated with your most recent unique commands from Haiku's bash history (`$HISTFILE`, `/boot/home/config/settings/bash_history`, or `~/.bash_history`). Clicking an item inserts it into the prompt without executing so you can review or edit it first.
- **Row 2:**
  - *Immediate execution:* `nano`, `make clean`, `make`, `make install`, `clear`
  - *Prompt injection (leaves cursor ready for arguments):* `chmod +x `, `mkdir `
- **Row 3:** **7 User-Defined Macro Buttons** customizable via **`SETTINGS → Configure User Buttons...`** with custom labels, command strings, and an **"Execute immediately on click"** toggle.

### Preferences & Persistence
- **Terminal Preferences (`SETTINGS → Terminal Preferences...`):**
  - Font Family (`Noto Sans Mono`, `DejaVu Sans Mono`, `be_fixed_font`)
  - Font Size (`8–36`, synchronized with **View → Zoom In / Out / Reset Zoom**)
  - Color Schemes (`Dark`, `Light`, `Retro`)
  - Scrollback Lines (`100–50000`)
  - Toggle **Sync File Browser with Terminal**
- Settings and custom button configurations are saved automatically under:
  - `/boot/home/config/settings/Termaku/TerminalLayout_prefs.cfg`
  - `/boot/home/config/settings/Termaku/TerminalLayout_buttons.cfg`

---

## 🛠️ Building from Source (Haiku OS)

### Prerequisites
- Haiku OS (R1/beta or newer)
- GCC (`g++`) and GNU `make`
- System libraries: `libbe`, `libbsd`, `libtranslation`

### Compile with `make`
```sh
make
./Termaku
```

### Or compile directly with `g++`
```sh
g++ -std=c++11 -O2 -Wall -Wextra -D_BSD_SOURCE -o Termaku \
    Settings.cpp PtySession.cpp TerminalView.cpp \
    FileBrowserView.cpp SettingsWindows.cpp MainWindow.cpp \
    -lbe -lbsd -ltranslation
```

### Application Icon
`icon.iom` is the Icon-O-Matic project source file. For the **About Termaku** dialog to display the `48×48` icon at runtime, export `icon.iom` from Icon-O-Matic as **`icon.hvif`** (HVIF) or **`icon.png`** (48×48 PNG) in the same directory as the `Termaku` executable (or attach it as a `BEOS:ICON` attribute on the binary).

---

## ⌨️ Keyboard Shortcuts

*(Uses Haiku's default Command key `Alt`, keeping `Ctrl+C`, `Ctrl+D`, `Ctrl+Z`, etc. free for the shell.)*

| Shortcut | Action |
|---|---|
| `Alt + N` | New Window |
| `Alt + O` | Open Current Folder in Tracker |
| `Alt + K` | Clear Buffer |
| `Alt + Q` | Exit |
| `Alt + C` | Copy Selection |
| `Alt + V` | Paste from Clipboard |
| `Alt + A` | Select All |
| `Alt + B` | Toggle File Browser Pane |
| `Alt + H` | Show / Hide Hidden Files |
| `Alt + R` | Refresh File Browser |
| `Alt + +` / `-` / `0` | Zoom In / Zoom Out / Reset Zoom |
| `Shift + PageUp` / `PageDown` | Scroll Terminal History |

---

## 🗂️ Project Structure

| File | Description |
|---|---|
| `Termaku.h` | Shared constants, `BMessage` codes, settings structs, and class declarations |
| `Settings.cpp` | Preferences/button persistence, color palettes, font resolution, quoting, and bash history loader |
| `PtySession.cpp` | POSIX/Haiku PTY setup (`openpty`), `/bin/bash` launch with `OSC 7` hook, reader thread, and clean exit |
| `TerminalView.cpp` | Native `BView` VT100/xterm-256color emulator, selection, clipboard, and zoom |
| `FileBrowserView.cpp` | Native `BListView` directory browser with folder-first sorting and dotfile filtering |
| `SettingsWindows.cpp` | Modal `PreferencesWindow`, `UserButtonsWindow`, and `AboutWindow` |
| `MainWindow.cpp` | Main dual-pane layout, command deck, dynamic `BASH HISTORY` menu, and `TerminalApp` |
| `Makefile` | Haiku OS build rules |
| `icon.iom` | Icon-O-Matic source icon |

---

## ⚖️ License & Credits

- **License:** Public Domain
- **Author:** GearPlot `-rjq` (2026) — [https://github.com/GearPlot](https://github.com/GearPlot)
- **Special Thanks:** Gemini AI
