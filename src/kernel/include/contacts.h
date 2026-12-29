/* WindClone — Contacts (annuaire partagé et journal d'appels). */
#ifndef WINDCLONE_CONTACTS_H
#define WINDCLONE_CONTACTS_H
void contactswin_open(void);
int  contactswin_active(void);
void contactswin_close(void);
void contactswin_draw(int x, int y, int w, int h);
void contactswin_click(int mx, int my, int x, int y, int w, int h);
void contactswin_key(int ch);
void contactswin_wheel(int delta);

/* Annuaire partagé avec le Téléphone, persisté dans /Users/<user>/contacts.txt. */
void contacts_store_load(void);
int  contacts_store_count(void);
const char *contacts_store_name(int i);
const char *contacts_store_phone(int i);
const char *contacts_store_email(int i);
const char *contacts_store_role(int i);
const char *contacts_store_photo(int i);

/* Journal d'appels partagé, persisté dans /Users/<user>/calls.txt. */
void calls_store_load(void);
int  calls_store_count(void);
const char *calls_store_name(int i);
const char *calls_store_number(int i);
const char *calls_store_when(int i);
int  calls_store_duration(int i);
int  calls_store_outgoing(int i);
void calls_store_add(const char *name, const char *number, int duration, int outgoing);

/* Construit /Users/<user>/<leaf> et garantit que le dossier existe. */
void contacts_user_path(char *out, int cap, const char *leaf);
#endif
