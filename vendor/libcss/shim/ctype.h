#ifndef WC_LIB_CSS_CTYPE_H
#define WC_LIB_CSS_CTYPE_H
static int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int isdigit(int c) { return c >= '0' && c <= '9'; }
static int isxdigit(int c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int isalnum(int c) { return isalpha(c) || isdigit(c); }
static int islower(int c) { return c >= 'a' && c <= 'z'; }
static int isupper(int c) { return c >= 'A' && c <= 'Z'; }
static int tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
#endif
