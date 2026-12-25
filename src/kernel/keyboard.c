/* WindClone — PS/2 keyboard driver (Intel 8042 controller).
 *
 * Encoding decision taken during bring-up: we KEEP the 8042's AT
 * translation filter ON and decode its set-1-style make/break stream
 * (break = make | 0x80), instead of selecting a scan code set on the
 * device itself. The controller applies the translation when the host
 * READS the data port, so the stream is uniform no matter what set the
 * device speaks internally (set 2 at power on; OVMF never reprograms
 * it) and regardless of bytes the firmware queued before us. A first
 * attempt that forced "raw set 1" on the device while translation was
 * still on got double-mapped garbage from QEMU's model ('a' arrived
 * as 0x03, decoded as '2') — the bug that decided the design.
 *
 * Every decoded key is recorded in the Phase 3 log ring — not echoed
 * to serial per keystroke — because a typing user would drown the
 * console. The one exception is the FIRST key ever decoded: CI sends a
 * QEMU `sendkey` and greps for that marker to prove the whole
 * IRQ1 -> scancode -> layout -> ring path works end to end.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "keyboard.h"
#include "desktop.h"
#include "startmenu.h"
#include "explorer.h"
#include "io.h"
#include "idt.h"
#include "log.h"
#include "serial.h"

#define KBD_DATA      0x60  /* read: scancode / write: device command */
#define KBD_STATUS    0x64  /* read: status byte                       */
#define KBD_CMD       0x64  /* write: controller command               */
#define STATUS_OUT    0x01  /* output buffer full — data to read       */
#define STATUS_IN     0x02  /* input buffer full — controller busy     */
#define STATUS_AUX    0x20  /* last byte came from the mouse port      */

/* --- controller plumbing (bounded: we are pre-interrupt here) -------- */

/* How many status reads a wait may spend. The 8042 answers in microseconds,
 * so a healthy controller returns on the first or second poll; the cap only
 * decides how long a dead one may hold up boot.
 *
 * The old cap was 1,000,000 with an `io_wait()` between reads. That is a
 * correct wait under TCG and a measured 33-second one under KVM in a nested
 * VM, because every `outb` to port 0x80 is a VM exit and a wait that can never
 * succeed paid for all of them: boot went from ~4 s to ~39 s with the stall
 * sitting between "pci: enumeration done" and "keyboard: 8042 live". 10,000
 * polls still give real hardware thousands of times the controller's answer
 * time (the `io_wait()` is a genuine ~1 us delay there) while a missing device
 * costs milliseconds instead of half a minute. */
#define KB_POLL_MAX 10000

static int kb_wait(uint8_t mask, uint8_t want)
{
    for (int i = 0; i < KB_POLL_MAX; i++) {
        uint8_t st = inb(KBD_STATUS);
        if ((st & mask) == want)
            return 1;
        io_wait();
    }
    return 0;
}

/* One look, no wait. This is what draining uses: "are there pending bytes?"
 * is a question a single status read answers, and asking it with kb_wait()
 * means waiting out the full poll budget for the byte that is *not* there -
 * which is exactly the stall described above. */
static int kb_try_read(uint8_t *b)
{
    if ((inb(KBD_STATUS) & STATUS_OUT) == 0)
        return 0;
    *b = inb(KBD_DATA);
    return 1;
}

static void kb_cmd(uint8_t c)
{
    if (kb_wait(STATUS_IN, 0))
        outb(KBD_CMD, c);
}

static void kb_send(uint8_t b)
{
    if (kb_wait(STATUS_IN, 0))
        outb(KBD_DATA, b);
}

/* One bounded poll for a device response byte; 1 = got one. */
static int kb_read(uint8_t *b)
{
    if (!kb_wait(STATUS_OUT, STATUS_OUT))
        return 0;
    *b = inb(KBD_DATA);
    return 1;
}

/* --- scan code set 1 -> US layout ------------------------------------- */

#define MAP_SIZE 0x45   /* make codes we know stop at 0x44 (F10) */

static const char map_plain[MAP_SIZE] = {
    [0x01] = 27,
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4', [0x06] = '5',
    [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9', [0x0B] = '0',
    [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l',
    [0x27] = ';', [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x39] = ' ',
};

/* French AZERTY. The scan code is the physical US position, so the letters
 * move and the number row becomes symbols; accented keys fall back to their
 * unaccented letter until the UI has a compose path. */
static const char map_azerty[MAP_SIZE] = {
    [0x01] = 27,
    [0x02] = '&', [0x03] = 'e', [0x04] = '"', [0x05] = '\'',
    [0x06] = '(', [0x07] = '-', [0x08] = 'e', [0x09] = '_',
    [0x0A] = 'c', [0x0B] = 'a', [0x0C] = ')', [0x0D] = '=',
    [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'a', [0x11] = 'z', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '^', [0x1B] = '$', [0x1C] = '\n',
    [0x1E] = 'q', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l', [0x27] = 'm',
    [0x28] = 'u', [0x29] = '`', [0x2B] = '*',
    [0x2C] = 'w', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = ',', [0x33] = ';', [0x34] = ':', [0x35] = '!',
    [0x39] = ' ',
};

static const char map_azerty_shift[MAP_SIZE] = {
    [0x01] = 27,
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
    [0x0A] = '9', [0x0B] = '0', [0x0C] = '*', [0x0D] = '+',
    [0x10] = 'A', [0x11] = 'Z', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
    [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
    [0x1A] = '~', [0x1B] = '$',
    [0x1E] = 'Q', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
    [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L', [0x27] = 'M',
    [0x28] = '%', [0x2B] = '*',
    [0x2C] = 'W', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
    [0x31] = 'N', [0x32] = '?', [0x33] = '.', [0x34] = '/', [0x35] = '!',
    [0x39] = ' ',
};

static int kb_azerty;

void keyboard_set_layout(int azerty)
{
    kb_azerty = azerty ? 1 : 0;
    serial_write(azerty ? "keyboard: layout azerty\n" :
                           "keyboard: layout qwerty\n");
}

int keyboard_layout(void)
{
    return kb_azerty;
}

static const char map_shift[MAP_SIZE] = {
    [0x01] = 27,
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%',
    [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')',
    [0x0C] = '_', [0x0D] = '+',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
    [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
    [0x1A] = '{', [0x1B] = '}',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
    [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L',
    [0x27] = ':', [0x28] = '"', [0x29] = '~', [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
    [0x31] = 'N', [0x32] = 'M', [0x33] = '<', [0x34] = '>', [0x35] = '?',
};

static int shift_down, caps_lock;
/* Left Ctrl (make 0x1D, break 0x9D in the translated stream). Tracked for the
 * same reason shift is: a shortcut key is a *combination*, and a decoder that
 * forgets which keys were held cannot tell Ctrl+S from the letter s. Right Ctrl
 * arrives as E0 1D and the E0 handler below eats the second byte, so it stays
 * untracked — one working Ctrl is the honest scope here. */
static int ctrl_down;
/* Left Alt and the left Windows key, for the same reason as Ctrl: a desktop
 * shortcut is a combination. Alt+Tab is the one every user tries first, and
 * the Windows key is the one Windows taught them to reach for; both need to
 * know whether the modifier is held when the next key arrives. Right Alt and
 * right Win arrive as E0 38 / E0 5C and are not tracked - one working Alt and
 * one working Win key is the scope, exactly as with Ctrl. */
static int alt_down;
/* The left Windows key and whether the chord it just ran was consumed. A tap
 * of Win on its own toggles the start menu, but Win+D must not do both: the
 * chord sets `win_chord`, and the Win release that follows sees it, clears it
 * and stays silent instead of opening a panel the user never asked for. */
static int win_down;
static int win_chord;
static int presses, releases;
static int first_key_reported;

/* --- the system-key ring ----------------------------------------------
 * Small on purpose: the idle loop drains it every wake-up, and a human can
 * press one shortcut between two repaints. Eight entries hold a burst (a held
 * Alt with several Tabs, then the release) without ever needing to block the
 * IRQ, which must not wait for a reader. A full ring drops the newest event,
 * the same rule the character ring already keeps. */
#define SYS_QUEUE 8
static volatile int sys_q[SYS_QUEUE];
static volatile int sys_head, sys_tail;

static void sys_push(int ev)
{
    int next = (sys_head + 1) % SYS_QUEUE;
    if (next == sys_tail)
        return;
    sys_q[sys_head] = ev;
    sys_head = next;
}

int keyboard_take_syskey(void)
{
    if (sys_tail == sys_head)
        return WC_SYS_NONE;
    int ev = sys_q[sys_tail];
    sys_tail = (sys_tail + 1) % SYS_QUEUE;
    return ev;
}

/* E0/E1 are multi-byte prefixes (arrows, right ctrl, pause...). We do
 * not route those anywhere yet, so the state machine just swallows the
 * byte that follows so it is never mistaken for a make code. */
enum { K_NORMAL, K_E0, K_E1 } kb_state;

/* --- line-editor queue -------------------------------------------------
 * The IRQ handler must not call into the shell (it runs in interrupt
 * context and the shell allocates, prints and can even start a process),
 * so the two are joined by this ring: IRQ writes, the idle loop drains.
 * 64 bytes is far more than a human can type during one repaint.
 */
#define KB_QUEUE 256
static volatile char kb_queue[KB_QUEUE];
static volatile int  kb_head, kb_tail;

static void kb_enqueue(char c)
{
    int next = (kb_head + 1) % KB_QUEUE;
    if (next == kb_tail)
        return;                 /* full: drop the newest, never overwrite */
    kb_queue[kb_head] = c;
    kb_head = next;
}

int keyboard_take_char(void)
{
    if (kb_tail == kb_head)
        return -1;
    char c = kb_queue[kb_tail];
    kb_tail = (kb_tail + 1) % KB_QUEUE;
    return (unsigned char)c;
}

/* --- the keyboard a program holds ----------------------------------------
 * The console ring above is the shell's, and until now it was the only one: an
 * IRQ1 byte had exactly one destination, which is why read(0) answered -ENOSYS
 * and why every "text editor" on this roadmap was really a viewer. This second
 * ring is the piece an editor needs, and it is deliberately not a per-process
 * table. One window can be on top, only the window on top is offered keys, and
 * so one owner is enough — a claim, not a routing table, and nothing to leak,
 * expire or rebalance when a pid is recycled.
 *
 * The bytes reach here from the idle loop, never from the IRQ: the decoder is
 * still the only thing that turns a scancode into a character, and the ring a
 * program reads holds finished characters.
 *
 * No lock, and the reason is the loop's shape rather than luck. The push below
 * runs in the idle loop between scheduler visits; a pop runs inside a syscall.
 * The idle loop cannot be re-entered while a process owns the CPU — a tick that
 * lands on the hlt() has no ring-3 context to switch to, so it returns to the
 * same iteration — and the visit is what runs syscalls. The two never interleave
 * on a core, and the volatile indices are the same discipline the console ring
 * above already keeps. */
#define KB_CAP 256
static volatile char cap_ring[KB_CAP];
static volatile int  cap_head, cap_tail;
static volatile int  cap_owner;          /* 0 = the console holds the keyboard */

void keyboard_own(int pid)
{
    if (pid == cap_owner)
        return;
    cap_owner = pid;
    /* A new owner starts from nothing. The old one's unread keys are dropped
     * rather than handed over: they were typed for a different program, and a
     * claim that leaks the previous holder's input would be worse than losing
     * them. */
    cap_head = cap_tail = 0;
}

int keyboard_owner(void)
{
    return cap_owner;
}

int keyboard_push(int ch)
{
    if (cap_owner == 0)
        return 0;
    int next = (cap_head + 1) % KB_CAP;
    if (next == cap_tail)
        return 0;                 /* full: the caller keeps the byte for the shell */
    cap_ring[cap_head] = (char)ch;
    cap_head = next;
    return 1;
}

int keyboard_pending(int pid)
{
    return pid == cap_owner && cap_head != cap_tail;
}

int keyboard_pop(int pid, void *buf, int len)
{
    if (pid != cap_owner || buf == NULL || len <= 0)
        return 0;
    char *out = (char *)buf;
    int n = 0;
    while (n < len && cap_tail != cap_head) {
        out[n++] = cap_ring[cap_tail];
        cap_tail = (cap_tail + 1) % KB_CAP;
    }
    return n;
}

/* --- the extended keys: the E0-prefixed make codes ---------------------
 * An arrow has no byte of its own in the set-1 stream: it arrives as E0 plus a
 * second make code, and until this release the decoder swallowed both. That is
 * why the editor's caret moved with Ctrl+B/F/P/N and why the roadmap kept
 * saying "the arrow keys are still not on the wire".
 *
 * The spelling chosen here is the one a terminal has used since the VT100:
 * ESC [ A Up, ESC [ B Down, ESC [ C Right, ESC [ D Left, ESC [ H Home,
 * ESC [ F End, and the three that need a number as ESC [ 3 ~ (Delete),
 * ESC [ 5 ~ (Page Up), ESC [ 6 ~ (Page Down). It is deliberately *not* a new
 * channel: the bytes go into the same two rings a letter does, so the prompt
 * and a ring-3 program read them through the read() they already have. The
 * price of that uniformity is that whoever consumes them must notice the ESC
 * and not type it - the shell and /bin/note each keep a small state machine
 * for exactly that, and both accept a sequence split across two IRQs.
 *
 * A release byte (E0 followed by make | 0x80) is dropped: letting go of a key
 * is not a second keypress, and repeating the sequence there would make one
 * arrow move two cells. Unknown extended codes are dropped too - a fake shift
 * (E0 2A) and the right Ctrl (E0 1D) have no character here, and inventing one
 * would put a byte on the wire nobody asked for. The Windows keys are the
 * exception, and they do not come through here at all: keyboard_decode()
 * claims E0 5B/5C for the start menu before kb_extended() is reached.
 */
static void kb_extended(uint8_t base)
{
    /* When the Run box is open, arrows become history navigation. */
    if (desktop_run_is_open() && (base == 0x48 || base == 0x50)) {
        kb_enqueue(base == 0x48 ? (char)0x1E : (char)0x1F);
        return;
    }
    /* The Start menu keeps its list under the keyboard: arrows move the
     * selection instead of pasting a CSI sequence into the search field. */
    if (startmenu_is_open() && (base == 0x48 || base == 0x50)) {
        kb_enqueue(base == 0x48 ? (char)0x1E : (char)0x1F);
        return;
    }
    /* While the Alt+Tab switcher is open, Alt and the arrows move the
     * choice: Left/Up backwards, Right/Down forwards. */
    if (alt_down && desktop_switcher_active() &&
        (base == 0x4B || base == 0x4D || base == 0x48 || base == 0x50)) {
        sys_push((base == 0x4B || base == 0x48) ? WC_SYS_ALT_TAB_BACK
                                                : WC_SYS_ALT_TAB);
        return;
    }
    /* Alt+Up in Explorer goes to the parent folder. */
    if (alt_down && base == 0x48 && desktop_explorer_focused() &&
        !desktop_typing() && !explorer_typing()) {
        sys_push(WC_SYS_NAV_UP);
        return;
    }
    /* Map the E0 make code to its CSI final byte and optional numeric
     * parameter. Plain arrows/Home/End use a letter final; Delete/PageUp/
     * PageDown use a number plus '~'. */
    char final = 0;
    int num = 0;   /* 0 = no numeric parameter */
    switch (base) {
    case 0x48: final = 'A'; break;   /* Up        */
    case 0x50: final = 'B'; break;   /* Down      */
    case 0x4D: final = 'C'; break;   /* Right     */
    case 0x4B: final = 'D'; break;   /* Left      */
    case 0x47: final = 'H'; break;   /* Home      */
    case 0x4F: final = 'F'; break;   /* End       */
    case 0x53: final = '~'; num = 3; break;  /* Delete    */
    case 0x49: final = '~'; num = 5; break;  /* Page Up   */
    case 0x51: final = '~'; num = 6; break;  /* Page Down */
    default:
        return;
    }

    /* Modifier parameter, xterm convention: Shift=1, Alt=2, Ctrl=4,
     * summed and added to 1. With no modifier the parameter is omitted so
     * the sequence stays the plain CSI form every consumer already parses. */
    int mod = 0;
    if (shift_down) mod |= 1;
    if (alt_down)   mod |= 2;
    if (ctrl_down)  mod |= 4;

    /* Build the full sequence into a small buffer. */
    char seq[16];
    int n = 0;
    seq[n++] = 0x1b;   /* ESC */
    seq[n++] = '[';
    if (mod != 0) {
        /* numeric parameter (1 for arrows/Home/End) then ';mod' */
        if (num != 0) {
            if (num >= 10) seq[n++] = (char)('0' + num / 10);
            seq[n++] = (char)('0' + num % 10);
        } else {
            seq[n++] = '1';
        }
        seq[n++] = ';';
        int p = mod + 1;
        if (p >= 10) seq[n++] = (char)('0' + p / 10);
        seq[n++] = (char)('0' + p % 10);
    } else if (num != 0) {
        if (num >= 10) seq[n++] = (char)('0' + num / 10);
        seq[n++] = (char)('0' + num % 10);
    }
    seq[n++] = final;
    seq[n] = '\0';

    if (KB_QUEUE - 1 - ((kb_head + KB_QUEUE - kb_tail) % KB_QUEUE) < n)
        return;
    for (int i = 0; i < n; i++)
        kb_enqueue(seq[i]);
}

static void keyboard_decode(uint8_t sc)
{
    if (kb_state == K_E0) {
        kb_state = K_NORMAL;
        /* The Windows key is the one E0 key with no character and a job: a
         * tap toggles the start menu, exactly as it does on the desktop this
         * one is modelled on. It acts on the *release*, so a chord that starts
         * with Win does not open the panel halfway through, and a chord that
         * consumed a letter suppresses the release entirely. */
        if (sc == 0x5B || sc == 0x5C) {          /* left / right Win, make   */
            win_down = 1;
            return;
        }
        if (sc == 0xDB || sc == 0xDC) {          /* left / right Win, break  */
            win_down = 0;
            if (win_chord)
                win_chord = 0;
            else
                sys_push(WC_SYS_WIN);
            return;
        }
        /* Win+arrow: the Aero Snap gestures the mouse already has. The chord
         * exists only here - further down, the layout turns an arrow into a
         * cursor sequence and the Win that was held would be lost, so the
         * combination must be claimed before kb_extended() sees it. `win_chord`
         * keeps the release that ends the chord from opening the start menu,
         * exactly as Win+D does. Arrow releases (E0 CB/CD/C8/D0) fall through
         * to the make-only guard and are dropped without a second event. */
        if (win_down) {
            int ev = WC_SYS_NONE;
            if (sc == 0x4B)       ev = WC_SYS_SNAP_LEFT;
            else if (sc == 0x4D)  ev = WC_SYS_SNAP_RIGHT;
            else if (sc == 0x48)  ev = WC_SYS_SNAP_UP;
            else if (sc == 0x50)  ev = WC_SYS_SNAP_DOWN;
            if (ev != WC_SYS_NONE) {
                sys_push(ev);
                win_chord = 1;
                return;
            }
        }
        /* Delete in Explorer moves the selected file to the Recycle Bin. The
         * physical Delete key is E0 53, so claim it here before it becomes the
         * CSI 3~ sequence used by text fields and programs. */
        if ((sc & 0x7F) == 0x53 && !ctrl_down && !alt_down && !shift_down &&
            !win_down && !(sc & 0x80) && desktop_delete_shortcut_owned() &&
            !desktop_typing()) {
            sys_push(WC_SYS_DELETE);
            return;
        }
        /* Ctrl+Alt+Del is the one extended chord the desktop owns: the
         * Delete key is E0 53, so it never reaches the normal (non-extended)
         * handler where the other chords are claimed. Claim it here before it
         * becomes a CSI sequence, or the secure screen never opens. */
        if ((sc & 0x7F) == 0x53 && ctrl_down && alt_down && !(sc & 0x80)) {
            sys_push(WC_SYS_SECURE);
            return;
        }
        if ((sc & 0x80) == 0)
            kb_extended(sc);
        return;
    }
    if (kb_state == K_E1) {
        /* pause sequence: E1 14 77 E0 ... eat until something else */
        kb_state = (sc == 0x14) ? K_E1 : K_NORMAL;
        return;
    }
    if (sc == 0xE0) { kb_state = K_E0; return; }
    if (sc == 0xE1) { kb_state = K_E1; return; }
    /* 0xF0 is a set-2 release prefix and 0x00 a spurious gap byte; neither is a
     * make code. 0xAA is NOT swallowed here: in the set-1 stream this decoder
     * reads it is the LeftShift *release* (make 0x2A | 0x80), and eating it as
     * the power-on BAT echo left shift held down forever the first time a chord
     * lifted it - so every key after an underscore came out uppercase. A real
     * BAT echo only arrives before any key has been pressed, when treating it as
     * "shift up" is a no-op; a LeftShift release must clear shift_down, so both
     * go to the release handler below. */
    if (sc == 0xF0 || sc == 0x00)
        return; /* set-2 release prefix / gap byte: not make codes */

    int release = (sc & 0x80) != 0;
    uint8_t base = sc & 0x7F;

    if (release) {
        releases++;
        if (base == 0x2A || base == 0x36)
            shift_down = 0;
        if (base == 0x1D)
            ctrl_down = 0;
        if (base == 0x38) {
            alt_down = 0;
            /* Letting go of Alt is the second half of Alt+Tab: the switcher
             * has been cycling while the key was held, and this is the moment
             * the highlighted window becomes the focused one. */
            sys_push(WC_SYS_ALT_UP);
        }
    } else {
        presses++;
        if (base == 0x2A || base == 0x36)
            shift_down = 1;
        if (base == 0x1D)
            ctrl_down = 1;
        if (base == 0x38)
            alt_down = 1;
        if (base == 0x3A)
            caps_lock = !caps_lock;
    }

    /* Win+Plus / Win+Minus / Win+Escape: accessibility magnifier. Claimed
     * before the character tables so the chord never leaks a printable key. */
    if (!release && win_down && !ctrl_down && !alt_down) {
        if (base == 0x0D || base == 0x4E) {
            sys_push(WC_SYS_MAGNIFY_IN); win_chord = 1; return;
        }
        if (base == 0x0C || base == 0x4A) {
            sys_push(WC_SYS_MAGNIFY_OUT); win_chord = 1; return;
        }
        if (base == 0x01) {
            sys_push(WC_SYS_MAGNIFY_CLOSE); win_chord = 1; return;
        }
    }

    /* F11 (set-1 make 0x57) is outside the character table on purpose: it is a
     * desktop shortcut that the focused program receives as the xterm CSI
     * sequence ESC [ 2 3 ~, so a video player can toggle fullscreen without
     * stealing a printable key. F12 and higher stay unmapped. */
    if (!release && base == 0x57 && !ctrl_down && !alt_down && !shift_down && !win_down) {
        serial_write("wm: function key F11\n");
        sys_push(WC_SYS_FULLSCREEN);
        return;
    }

    /* Browser zoom chords: Ctrl+= / Ctrl++ / keypad+ -> 29, Ctrl+- /
     * keypad- -> 30, Ctrl+0 / keypad0 -> 31. They are handled before the
     * printable filter because '=' and keypad keys are not control letters. */
    if (!release && ctrl_down && !alt_down && !win_down) {
        if (base == 0x0D || base == 0x4E) { kb_enqueue(29); return; }
        if (base == 0x0C || base == 0x4A) { kb_enqueue(30); return; }
        if (base == 0x0B || base == 0x52) { kb_enqueue(31); return; }
    }

    /* Report only printable makes; releases are proven by the counters
     * (presses must equal releases once a key has completed its cycle,
     * which the local-test sendkey check asserts out-of-band). */
    if (release || base >= MAP_SIZE)
        return;

    /* While the Run dialog owns the keyboard, no Win+X chord may fire: the
     * modifier can be stuck from the Win+R that opened it, and a stray chord
     * (Win+L in particular) would lock the session mid-command. Force the
     * modifier released so every following letter types normally. */
    if (desktop_run_is_open())
        win_down = 0;

    /* The two chords the desktop owns, taken before the layout turns them into
     * characters: Tab is a real character and Ctrl+W is a control code, so the
     * *combination* is the only thing that can mean the shortcut. Neither is
     * enqueued as a byte, which is what keeps Alt+Tab from typing a tab at the
     * prompt and Ctrl+Alt+W from reaching a program's read(). */
    if (base == 0x0F && alt_down) {
        if (shift_down)
            sys_push(WC_SYS_ALT_TAB_BACK);
        else
            sys_push(WC_SYS_ALT_TAB);
        return;
    }
    /* Ctrl+Tab / Ctrl+Shift+Tab reach the focused program as control bytes:
     * 15 next and 16 previous, the same bytes Ctrl+P uses for previous. */
    if (base == 0x0F && ctrl_down && !alt_down && !win_down) {
        kb_enqueue(shift_down ? 16 : 15);
        return;
    }
    /* Alt+Enter opens the Properties window for the selected item. Consume
     * the chord so the Enter does not also open or insert a newline. */
    if (base == 0x1C && alt_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_PROPERTIES);
        return;
    }
    /* Alt+F4 closes the focused window - the other chord every user of the
     * desktop this one follows tries without being told. F4 has no printable
     * spelling in the layout table, so consuming the chord here costs nothing
     * a document could have wanted. */
    if (base == 0x3E && alt_down) {
        sys_push(WC_SYS_CLOSE);
        return;
    }
    /* Alt+Space opens the window system menu. */
    if (base == 0x39 && alt_down) {
        sys_push(WC_SYS_MENU);
        return;
    }
    /* Ctrl+Shift+Esc opens the task manager. */
    if (base == 0x01 && ctrl_down && shift_down && !alt_down && !win_down) {
        sys_push(WC_SYS_TASKMGR);
        return;
    }
    /* Ctrl+Shift+S saves the Bloc-notes document directly. */
    if (base == 0x1F && ctrl_down && shift_down && !alt_down && !win_down) {
        sys_push(WC_SYS_SAVE_DIRECT);
        return;
    }
    /* Ctrl+Shift+T reopens the last closed tab in the browser. */
    if (base == 0x14 && ctrl_down && shift_down && !alt_down && !win_down) {
        sys_push(WC_SYS_REOPEN_TAB);
        return;
    }
    /* Ctrl+Esc opens the start menu. */
    if (base == 0x01 && ctrl_down && !alt_down && !win_down) {
        sys_push(WC_SYS_CTRL_ESC);
        return;
    }
    if (base == 0x11 && alt_down && ctrl_down) {
        sys_push(WC_SYS_WALLPAPER);
        return;
    }
    /* Win+D shows the desktop, the third chord the window manager owns. The
     * letter is consumed like the Tab above: a desktop toggle must not leave
     * a 'd' in a command line or in a document. `win_chord` is what keeps the
     * Win release at the end of the chord from also toggling the start menu. */
    if (base == 0x20 && win_down && !ctrl_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_DESKTOP);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+R opens the Run dialog. The letter never reaches a line editor or a
     * program: the chord is a desktop command, and `win_chord` keeps the Win
     * release at its end from toggling the start menu as well. */
    if (base == 0x13 && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_RUN);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+L locks the session. The L never reaches a document. */
    if (base == 0x26 && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_LOCK);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+E opens File Explorer. */
    if (base == 0x12 && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_EXPLORER);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+Shift+S starts the interactive screen capture. */
    if (base == 0x1F && win_down && shift_down && !ctrl_down && !alt_down &&
        !desktop_run_is_open()) {
        sys_push(WC_SYS_SNIP);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+S opens global search. */
    if (base == 0x1F && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_SEARCH);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+V opens the clipboard history. */
    if (base == 0x2F && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_CLIPBOARD_HISTORY);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+I opens Paramètres. */
    if (base == 0x17 && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_SETTINGS);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+A opens the notification centre. */
    if (base == 0x1E && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_NOTIFICATIONS);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+M minimises every window. */
    if (base == 0x32 && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_MINIMIZE_ALL);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+Z opens the snap layout picker for the active window. */
    if (win_down && !ctrl_down && !desktop_run_is_open() &&
        ((kb_azerty && base == 0x11) || (!kb_azerty && base == 0x2C))) {
        sys_push(WC_SYS_SNAP_LAYOUT);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+Tab opens Task View. */
    if (base == 0x0F && win_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_TASKVIEW);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+Ctrl+D creates a new virtual desktop. */
    if (base == 0x20 && win_down && ctrl_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_NEWDESKTOP);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* Win+Ctrl+Left/Right switches virtual desktop. */
    if (base == 0x4B && win_down && ctrl_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_PREVDESKTOP);
        win_chord = 1;
        win_down = 0;
        return;
    }
    if (base == 0x4D && win_down && ctrl_down && !desktop_run_is_open()) {
        sys_push(WC_SYS_NEXTDESKTOP);
        win_chord = 1;
        win_down = 0;
        return;
    }
    /* F1 opens the help/cheatsheet: the command list comes from the same
     * dispatch the prompt uses, so it cannot drift from what really runs. */
    if (base == 0x3B && !ctrl_down && !alt_down && !shift_down && !win_down) {
        serial_write("wm: function key F1\n");
        sys_push(WC_SYS_HELP);
        return;
    }
    /* Ctrl+C/V/X belong to the built-in editors and Explorer; everywhere else
     * (a program window, the terminal) they stay control bytes so the focused
     * program can copy/paste and the console can paste or interrupt itself. */
    if (ctrl_down && !alt_down && !win_down && desktop_ctrl_shortcut_owned()) {
        if (base == 0x2E) { sys_push(WC_SYS_COPY); return; }
        if (base == 0x2F) { sys_push(WC_SYS_PASTE); return; }
        if (base == 0x2D) { sys_push(WC_SYS_CUT); return; }
    }
    /* Ctrl+N: new folder in Explorer only. Elsewhere (the browser's
     * next-tab chord) the control byte must reach the focused program. */
    if (base == 0x31 && ctrl_down && !alt_down && !win_down
        && desktop_explorer_focused()) {
        sys_push(WC_SYS_NEWFOLDER);
        return;
    }
    /* F2: rename. */
    if (base == 0x3C && !ctrl_down && !alt_down && !shift_down && !win_down) {
        serial_write("wm: function key F2\n");
        sys_push(WC_SYS_RENAME);
        return;
    }
    /* F3: focus search. */
    if (base == 0x3D && !ctrl_down && !alt_down && !shift_down && !win_down) {
        serial_write("wm: function key F3\n");
        sys_push(WC_SYS_SEARCH);
        return;
    }
    /* F5: refresh. */
    if (base == 0x3F && !ctrl_down && !alt_down && !shift_down && !win_down) {
        serial_write("wm: function key F5\n");
        sys_push(WC_SYS_REFRESH);
        return;
    }
    /* Ctrl+Alt+Del: secure screen. */
    if (base == 0x53 && ctrl_down && alt_down && !shift_down && !win_down) {
        sys_push(WC_SYS_SECURE);
        return;
    }
    /* Delete: move to recycle bin. */
    if (base == 0x53 && !ctrl_down && !alt_down && !shift_down && !win_down) {
        sys_push(WC_SYS_DELETE);
        return;
    }
    /* Escape: close dialog / cancel. */
    if (base == 0x01 && !ctrl_down && !shift_down && !win_down) {
        /* Alt held: Escape cancels the Alt+Tab switcher. */
        sys_push(WC_SYS_ESCAPE);
        return;
    }

    char c = shift_down ? map_shift[base] : map_plain[base];
    if (kb_azerty) {
        char az = shift_down ? map_azerty_shift[base] : map_azerty[base];
        if (az != 0)
            c = az;
    }
    if (c == 0)
        return;                    /* a modifier or an unknown: counted, not typed */

    if (ctrl_down) {
        /* Ctrl makes a letter name the control byte it stands for: Ctrl+A is 1
         * ... Ctrl+Z is 26, the same convention every PC keyboard has used since
         * the IBM XT, and the reason a program can be given a shortcut without
         * inventing a key code of its own. Any other key held with Ctrl is
         * swallowed rather than typed — a shortcut that also dropped a character
         * into the document would be worse than no shortcut at all. */
        char lower = (char)(c | 0x20);
        if (lower < 'a' || lower > 'z')
            return;
        if (lower == 'z') { sys_push(WC_SYS_UNDO); return; }
        if (lower == 'y') { sys_push(WC_SYS_REDO); return; }
        c = (char)(lower - 'a' + 1);
    } else if (caps_lock && c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }

    /* Enter, Backspace and Tab are control characters, and they are exactly what
     * a line editor needs, so they pass the printable-only filter — along with
     * the Ctrl letters above, which are how a program gets a command at all.
     * Holding Ctrl is the proof that the byte below 32 was *asked for*: nothing
     * else in these tables can produce one, so a stray control code from an
     * unknown scancode still stops here instead of reaching a document. */
    if (c < 32 && c != '\n' && c != '\b' && c != '\t' && c != 27 && !ctrl_down)
        return;

    kb_enqueue(c);

    if (!first_key_reported) {
        first_key_reported = 1;
        serial_write("keyboard: key decoded end-to-end\n");
    }
    if (c >= 32 && c < 127)
        log_message("key: '%c' down (sc 0x%02x)", c, base);
    else
        log_message("key: code %d down (sc 0x%02x)", (int)c, base);
}

/* --- IRQ1 -------------------------------------------------------------
 * Called with interrupts disabled (the stub already hid the PIC line).
 * Drain every queued byte: QEMU can coalesce press+release while the
 * CPU sat in a long hlt.
 */
void keyboard_irq(void)
{
    for (int guard = 0; guard < 32; guard++) {
        uint8_t st = inb(KBD_STATUS);
        if ((st & STATUS_OUT) == 0)
            break;
        uint8_t b = inb(KBD_DATA);
        if ((st & STATUS_AUX) == 0)
            keyboard_decode(b);
        /* mouse bytes (Phase 8 driver) are dropped for now */
    }
}

/* --- init -------------------------------------------------------------- */

void keyboard_init(void)
{
    uint8_t b;
    uint8_t mode = 0x41;    /* sane fallback: translate on + kbd IRQ on */

    /* Controller command byte. We deliberately KEEP the AT translation
     * filter ON instead of fighting it: while translated mode is on,
     * the 8042 converts whatever scan code set the device speaks
     * (set 2 is the PS/2 power-up default; OVMF never reprograms it)
     * into the raw set-1 make/break encoding — exactly what our layout
     * tables decode. It also applies the conversion at READ time, so
     * bytes the firmware queued before us come out clean too. That is
     * why no F0 set-selection commands are needed at all.
     * Bit-layout footnote (a real compatibility swamp): QEMU models the
     * original Intel 8042 layout (KBD_INT=0x01, DISABLE_KBD=0x10,
     * KCC=0x40) while 90s PS/2 hardware uses a different one (bit0
     * translate, bit1 IRQ1...). We therefore READ the live mode byte
     * from the controller and only OR safety bits onto it — a no-op on
     * any machine whose firmware configured the port correctly, and a
     * repair if it did not. Clearing 0x10 only ever helps: it is
     * "kbd interface disabled" on QEMU and "aux disabled" on PS/2
     * hardware (we have no aux device yet). */
    kb_cmd(0x20);
    if (kb_read(&b))
        mode = b;
    mode = (uint8_t)((mode & ~0x10u) | 0x41u);
    kb_cmd(0x60);
    kb_send(mode);

    kb_cmd(0xAE);               /* enable keyboard interface (not AD!) */

    /* Make sure scanning is on (BIOS/bootloader may have left it off
     * after reading via int 16h); F4 is harmless if it already is. */
    kb_send(0xF4);
    while (kb_try_read(&b))      /* swallow FA ack / BAT leftovers, no wait */
        ;

    serial_write("keyboard: 8042 live, translated set 1 (irq1 armed)\n");

    /* IRQ1 -> PIC vector 41; unmask AFTER the ports are sane. */
    pic_unmask(1);
    serial_write("step: keyboard live\n");
}

int keyboard_presses(void)
{
    return presses;
}

int keyboard_releases(void)
{
    return releases;
}

int keyboard_ctrl_down(void) { return ctrl_down; }
int keyboard_shift_down(void) { return shift_down; }
