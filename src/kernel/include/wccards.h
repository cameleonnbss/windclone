/* WindClone — petit moteur de cartes reutilisable (v0.1.811).
 *
 * Regles pures partagees par les jeux de cartes du bureau : encodage d'une
 * carte (suit * 13 + rank - 1), deck complet, melange de Fisher-Yates avec
 * un generateur fourni par l'appelant, et possibilites de pose au tableau
 * (couleur alternee, rang decroissant, roi sur colonne vide) ou a la
 * fondation (rang suivant de la meme couleur). Aucun etat global : chaque
 * jeu garde ses propres tableaux et peut reutiliser ces fonctions.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WCCARDS_H
#define WINDCLONE_WCCARDS_H

#include <stdint.h>

#define WC_CARD_COUNT 52
#define WC_SUIT_SPADE   0
#define WC_SUIT_HEART   1
#define WC_SUIT_DIAMOND 2
#define WC_SUIT_CLUB    3

static inline int wc_card_valid(uint8_t c) { return c < WC_CARD_COUNT; }
static inline int wc_card_rank(uint8_t c) { return (int)(c % 13) + 1; }
static inline int wc_card_suit(uint8_t c) { return (int)(c / 13); }
static inline int wc_suit_red(int suit) {
    return suit == WC_SUIT_HEART || suit == WC_SUIT_DIAMOND;
}
static inline uint8_t wc_card_make(int rank, int suit) {
    return (uint8_t)(suit * 13 + rank - 1);
}

static inline void wc_deck_fill(uint8_t *deck) {
    for (int i = 0; i < WC_CARD_COUNT; i++) deck[i] = (uint8_t)i;
}

static inline void wc_deck_shuffle(uint8_t *deck, uint32_t (*rnd)(void)) {
    for (int i = WC_CARD_COUNT - 1; i > 0; i--) {
        int j = (int)(rnd() % (uint32_t)(i + 1));
        uint8_t t = deck[i];
        deck[i] = deck[j];
        deck[j] = t;
    }
}

static inline int wc_card_to_foundation(uint8_t card, uint8_t top_rank) {
    return wc_card_valid(card) && wc_card_rank(card) == (int)top_rank + 1;
}

static inline int wc_card_to_tableau(uint8_t card, uint8_t top, int empty_col) {
    if (!wc_card_valid(card)) return 0;
    if (empty_col) return wc_card_rank(card) == 13;
    return wc_suit_red(wc_card_suit(top)) != wc_suit_red(wc_card_suit(card)) &&
           wc_card_rank(top) == wc_card_rank(card) + 1;
}

#endif
