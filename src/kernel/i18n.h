#ifndef I18N_H
#define I18N_H

/* 0 = Français, 1 = English */
extern int i18n_lang;

void i18n_set_lang(int lang);
int  i18n_get_lang(void);

/* Returns the string for the given key in the current language. */
const char *tr(const char *key);

#endif
