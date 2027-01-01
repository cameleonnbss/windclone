# WindClone third-party notices

WindClone is MIT-licensed original code. It also bundles third-party
components under their own compatible licenses. The full list, with versions,
sources and license files, is in `docs/CREDITS.md`; per-resource notices are
kept beside the resources (for example `resources/icons/NOTICE.md`).

## Snake QR

- Source: `resources/freeware/snakeqr/snake.c` and
  `resources/freeware/snakeqr/LICENSE`
- Upstream: Sacode, https://github.com/EimaMei/snake-qr
- Original game code: Copyright (c) 2020 MattKC
- Fork: Copyright (c) 2023 Sacode
- License: MIT

```
MIT License

Copyright (c) 2023 Sacode
Copyright (c) 2020 MattKC

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

The WindClone startup file `resources/freeware/snakeqr/crt.c` and all changes
around it are original WindClone code under the MIT license in `LICENSE`.

## Lot navigateur 0.1.780 — dav1d 1.5.0 (AVIF)

Le decodeur AV1 **dav1d 1.5.0** est vendorise dans `vendor/dav1d/`
(source VideoLAN, <https://code.videolan.org/videolan/dav1d>). Il est utilise
uniquement pour decoder le flux AV1 des images AVIF dans le navigateur
WindClone. Licence BSD-2-Clause, texte integral dans `vendor/dav1d/COPYING` :

```
Copyright (c) 2018-2019, VideoLAN and dav1d authors
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

Les adaptations WindClone (portage freestanding, arene `mmap`, parseur AVIF,
proxy CONNECT, favoris/historique/session) sont du code original sous licence
MIT du projet. Aucun code Microsoft ni asset Windows n'est inclus.

## gron v0.7.1

`resources/freeware/gron.exe` (sha256 0a71ee15455ff202bfce1cf4f1b3b917db55ba0224e72339ea554d255b57412e)
is the unmodified gron v0.7.1 Windows amd64 binary by Tom Hudson, distributed
under the MIT License; the full license text is in
`resources/freeware/gron-LICENSE.txt`. Source: https://github.com/tomnomnom/gron

## Lot programmes graphiques libres 0.1.782

- **TinyCalc** : logiciel libre, auteur non nomme dans le README ; binaire et
  source dans `resources/freeware/TinyCalc*`.
- **TinyNotebook** : Copyright (c) 2026 Isaac Hronopoulos, licence MIT,
  https://github.com/iSaaacH/TinyNotebook ; texte integral dans
  `resources/freeware/TinyNotebook-LICENSE.txt`.
- **Shiyin** : auteurs du depot https://github.com/zuihaodmianhua/shiyin,
  licence MPL-2.0 ; texte integral dans `resources/freeware/Shiyin-LICENSE.txt`.
- `resources/freeware/Shiyin-demo.wav` et `Shiyin-make_media.py` sont generes
  par WindClone (code original MIT).



## SQLite 3.55.0

`resources/freeware/sqlite3.exe` is a compact Windows x64 build of the SQLite
3.55.0 command-line shell made from the official public-domain amalgamation
https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip (sha256
`c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782`), with a
reduced shell feature set and local UCRT shims (MIT, WindClone). Since it is a
modified build, the source archive above is available under its public-domain
terms; the licence text is in `resources/freeware/sqlite3-LICENSE.txt`.

## NASM 2.16.03

`resources/freeware/nasm.exe` (sha256
a93276636266516421cc9b422f47476c21f7a2949f1ae251556b2f1d33a3be04) is the
unmodified NASM 2.16.03 Windows x64 binary by The NASM Authors, distributed
under the 2-clause BSD licence; the licence text is in
`resources/freeware/nasm-LICENSE.txt` and the source archive in
`resources/freeware/nasm-2.16.03-source.tar.xz`. Source:
https://www.nasm.us/pub/nasm/releasebuilds/2.16.03/

## picol 2

`resources/freeware/picol.exe` is a Windows x64 build of Picol 2 by Salvatore
Sanfilippo (antirez), distributed under the BSD-3-Clause licence; the source
is in `resources/freeware/picol/picol.c` and the licence text in
`resources/freeware/picol-LICENSE.txt`. The startup and shims in
`resources/freeware/picol/crt.c` are MIT, WindClone.
Source: https://github.com/antirez/picol

## c4 (C in four functions)

`resources/freeware/c4.exe` is a Windows x64 build of c4 by Robert Swierczek,
distributed under the GNU General Public License v2.0; the unmodified source is
in `resources/freeware/c4/c4.c`, the licence text in
`resources/freeware/c4-LICENSE.txt` (`GPL-2.0`), and the startup and UCRT fd
shims in `resources/freeware/c4/crt.c` are MIT, WindClone.
Source: https://github.com/rswier/c4
