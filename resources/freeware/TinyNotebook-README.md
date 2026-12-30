# Tiny Notebook

A 47 KB tabbed notepad for Windows that sits in the tray and opens instantly on a hotkey.

No Copilot, no ribbon, no fonts menu, no bold, no AI, no telemetry, no .NET, no Electron.
Just tabs and text.

| | Tiny Notebook | Windows 11 Notepad |
|---|---|---|
| Executable | **47 KB** | ~1 MB + WinAppSDK/XAML stack |
| Memory, hidden in tray | **0.6-1.3 MB** working set | 40-90 MB |
| Memory, window open | **~9 MB** (mostly shared theme/GDI pages) | 40-90 MB |
| Threads | **1** | 20+ |
| Cold start | instant (it is already running) | ~1 s |
| Runtime needed | none - plain Win32 | Windows App SDK |

## What it does

- **F8 anywhere** shows it; **F8 again** hides it. **Ctrl+Alt+N** always works too.
  It stays resident, so there is no launch delay.
- **Tabs** across the top, one tab per note.
- Windows-7-era Notepad layout: menu bar, sunken text area, Lucida Console 10,
  status bar with `Ln 1, Col 1` and the zoom level.
- **Everything autosaves.** No Save dialogs, no "do you want to save changes", no filenames.
  Notes live in a single file: `%APPDATA%\TinyNotebook\notes.dat`.
- Tab names come from the first line of each note, automatically.
- Up to 99 notes.

## Keys

| Key | Action |
|---|---|
| `F8` | show / hide from anywhere in Windows |
| `Ctrl+Alt+N` | same thing, always available (never intercepted by laptop F-keys) |
| `Ctrl+N` | new note |
| `Ctrl+B` | previous note |
| `Ctrl+Tab` / `Ctrl+PgDn` | next note |
| `Ctrl+Shift+Tab` / `Ctrl+PgUp` | previous note |
| `Ctrl+1` ... `Ctrl+9` | jump to note 1-9 |
| `Ctrl+W` | delete the current note (asks first if it has text) |
| `Ctrl+S` | force a save (it already saves by itself) |
| `Esc` | hide |
| `Ctrl+Q` | quit completely |
| `Ctrl` + mouse wheel, `Ctrl` `+`/`-`, `Ctrl+0` | text size |
| `Ctrl+Backspace` | delete previous word (the thing Notepad never fixed) |
| `Ctrl+A` | select all |
| `F5` | insert time and date |

Middle-click a tab to delete it. Double-click empty tab space for a new one.

## Menus

`File` new / delete note, save now, export, hide, exit.
`Edit` undo, cut, copy, paste, delete, select all, time/date.
`View` next / previous note, zoom, word wrap, status bar.
`Tools` set shortcut key, start with Windows. `Help` about.

No fonts dialog, no bold, no Copilot, no "search with Bing".

## Tray icon

Right-click it for: Show, **Set shortcut key...**, Start with Windows, Export all notes to
`.txt`, Exit.

## Install

Run `install.bat`. It copies the exe to `%LOCALAPPDATA%\TinyNotebook`, adds a Start Menu
shortcut, sets it to start with Windows, and launches it.

`uninstall.bat` reverses that and leaves your notes alone.

## If F8 does nothing

Tiny Notebook installs a low-level keyboard hook and **swallows** F8, so when your
keyboard sends a real F8 nothing else on the system reacts to it - including airplane
mode.

The catch is laptops where the F-row is owned by the firmware or an OEM utility
(Lenovo `FnHotkeyUtility`, HP/Dell equivalents). There, pressing the key sends an
airplane-mode HID event and **no F8 keystroke ever reaches Windows**, so no application
can intercept it. Pick whichever fix you prefer:

1. **Use `Ctrl+Alt+N`** - always registered, never touched by the F-row.
2. **Press `Fn+F8`** - on hotkey-mode laptops that sends the real F8, and works today.
3. **Turn on Fn-lock**, usually `Fn+Esc` on Lenovo, or set *Hotkey Mode* / *Action Keys
   Mode* / *Function key behavior* to "function keys first" in the BIOS. Then plain F8
   is a real F8 everywhere.
4. **Rebind**: tray icon or `Tools > Set shortcut key...`, then press whatever you want.

## Build

Needs Visual Studio Build Tools (C compiler + Windows SDK). Then:

```
build.bat
```

`makeicon.py` regenerates the icon; it needs nothing but a stock Python 3.

## How it stays this small

- Straight Win32 API. The text area is the OS `EDIT` control, the tabs are
  `SysTabControl32` - both already loaded in every Windows session.
- **No C runtime at all** (`/NODEFAULTLIB`, custom entry point, hand-written `memset`
  and `memcpy`), so the binary is code and nothing else.
- One thread of our own, no background workers, no timers except a 2.5 s autosave that stops when
  you stop typing.
- Only the active note is in the edit control; the rest are flat UTF-16 blocks on the
  process heap.
- Working set is trimmed back to the OS every time the window hides.

MIT licensed. Do whatever you like with it.
