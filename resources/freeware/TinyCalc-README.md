# TinyCalc
Smallest full-featured Windows calculator under 50 KB

TinyCalc is a compact, fast, resizable calculator for Windows built entirely with the Win32 API and free/open-source tools.  
It uses no frameworks, no .NET, no MFC, and no dedicated APIs beyond the core Windows API.  
The entire application is implemented in a single C++ source file.

TinyCalc demonstrates how much functionality can fit into a very small executable while remaining fully native and dependency-free.

---

## Features

TinyCalc includes the essential calculator functions:

- Basic arithmetic: +, -, *, /
- Memory keys: MC, MR, M+, M-
- Percent (%)
- Backspace (←)
- Negate (+/-)
- Decimal input
- Keyboard input support
- Resizable window with dynamic button layout
- Square window corners (no Windows 11 rounded frames)
- Clean numeric formatting using %.10g
- No frameworks, no runtime dependencies, no dedicated APIs

All functionality is implemented using only Win32 API calls.

---

## Size

- Typical executable size: 35–48 KB (MinGW-w64, optimized)
- Source code: single file (calc.cpp)
- Dependencies: none

---

## Build Instructions

TinyCalc builds cleanly with both MinGW-w64 (WinLibs) and MSVC.

### MinGW-w64 (WinLibs)

Use the following build command:

```bash
g++ -Os -s calc.cpp -o TinyCalc.exe -lgdi32 -luser32 -ldwmapi -municode -mwindows
```

Explanation of flags:

-Os: optimize for size  
-s: strip symbols  
-municode: Unicode entry point  
-mwindows: GUI subsystem  
-ldwmapi: required to disable rounded corners  
-lgdi32 -luser32: core Win32 GUI libraries  

### MSVC

```
cl /Os /O1 /DUNICODE /D_UNICODE calc.cpp user32.lib gdi32.lib dwmapi.lib ^
    /link /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup
```

---

## Project Structure

```
TinyCalc/
 ├── calc.cpp
 └── README.md
```

---

## Technical Notes

- Uses CreateWindowW, MoveWindow, GetClientRect, and other core Win32 functions.
- Buttons are created once and repositioned on WM_SIZE.
- No dynamic memory allocations.
- No STL containers.
- No external libraries.
- Square corners forced using DwmSetWindowAttribute.
- Clean formatting using swprintf with %.10g.

---

## Tested On

- Windows 10  
- Windows 11 (rounded corners disabled automatically)  
- MinGW-w64 (WinLibs)  
- MSVC (x64 Native Tools)

---

## License

TinyCalc is free and open-source software.  
You may use, modify, and distribute it.

---

## Credits

Built with Win32 API and free/open-source tools.
