# Credits and provenance — browser / Edge UI lot (0.1.586)

This file lists the provenance of code and resources used by the browser and
its Edge-style UI. No third-party source code, font, bitmap or icon file was
vendored in this lot: the chrome icons are hand-drawn masks in
`src/user/browser_gfx_ui.c` (original WindClone work, MIT like the project).

## HTML/CSS engine evaluation (not vendored yet)

The in-house HTML/CSS engine is kept for 0.1.586. Two free portable engines
were evaluated for a later lot; their licences are compatible with the
project (MIT):

| Project | Role | Licence | Notes |
| --- | --- | --- | --- |
| litehtml (https://github.com/litehtml/litehtml) | HTML/CSS layout and rendering, C++17 | BSD-3-Clause, Copyright (c) 2013 Yuri Kobets | Needs gumbo-parser (Apache-2.0) for HTML5 parsing, a container implementation for fonts/images/drawing, and the C++ standard library subset (std::string/vector/map) that WindClone's freestanding libsupc++ build can provide; exceptions/RTTI must be disabled or shimmed. |
| NetSurf libcss (https://github.com/netsurf-browser/libcss) | CSS parser and selection, C | MIT | Depends on libparserutils and libwapcaplet. Designed for small embedded systems. |
| NetSurf libdom (https://github.com/netsurf-browser/libdom) | W3C DOM, C | MIT | Depends on libwapcaplet, libparserutils and an HTML parser (hubbub, MIT). |
| NetSurf libwapcaplet / libparserutils / hubbub | String interning, parser utilities, HTML5 parser, C | MIT | Small C libraries with no mandatory OS dependency. |

Port considerations recorded for the next lot: the browser ELF is close to
the kernel ELF memory cap (about 430 KiB of BSS headroom), so any port must
either trim the existing browser buffers or raise the documented ELF limit;
the kernel exposes no libc/POSIX `malloc`/`stdio` to userland, so allocation
and parser I/O hooks must be adapted to WindClone's userland. No port was
started in 0.1.586.

## Existing project credits

The repository root `CREDITS.md` keeps the general WindClone credits
(Linux/BSD data structures, third-party libraries already in the tree).
