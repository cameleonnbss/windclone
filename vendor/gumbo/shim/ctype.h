#ifndef WC_GUMBO_CTYPE_H
#define WC_GUMBO_CTYPE_H
static int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int isalnum(int c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
#endif
