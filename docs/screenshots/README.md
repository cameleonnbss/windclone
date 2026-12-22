# Screenshots

Each PNG here is the framebuffer of a QEMU run, captured after real PS/2 mouse
and keyboard input (the monitor sequence of `tools/qemu-desktop.py`). They are
not mock-ups.

The 0.1.422 set (beta):

| File | Scenario |
|---|---|
| `login.png` | Locked session screen with AZERTY/QWERTY and the optional password |
| `desktop.png` | Desktop after sign-in, Bloom wallpaper, Windows icons and taskbar |
| `wallpaper.png` | Wallpaper alone, with the windows hidden |
| `explorer.png` | File Explorer with sidebar, address bar and file list |
| `start-menu.png` | Start menu with pinned applications and search |
| `settings.png` | Settings |
| `notepad.png` | Notepad |
| `paint.png` | Paint |
| `github.png` | Browser showing github.com over HTTPS with a verified certificate |
| `youtube.png` | Browser showing the YouTube home page with its video grid |
| `youtube-play.png` | Video player decoding a real YouTube DASH stream (H.264 video, separate AAC audio) |

The account in the captures is the default local account, `user`. All the
ISO builds boot live from RAM, so no user name from a real person is stored or
shown.

The captures come from a 1024x768 framebuffer with the beta build `0.1.422`.
