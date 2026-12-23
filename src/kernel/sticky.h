#ifndef WINDCLONE_STICKY_H
#define WINDCLONE_STICKY_H

/* Small floating colour notes on the desktop. They persist in /sticky.ini,
 * can be stacked, edited with the keyboard and read back after a reboot. */
void sticky_open(void);
void sticky_load(void);
void sticky_draw(int mx, int my, int W, int H);
int  sticky_click(int mx, int my, int W, int H);
int  sticky_key(int ch);
int  sticky_typing(void);
void sticky_blur(void);

#endif
