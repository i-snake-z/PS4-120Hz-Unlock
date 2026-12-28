#include "order.h"

/*
 * What "alphabetical" means here. The list used to be sorted by title id -
 * CUSA00001 ... CUSA20499 - which is the order the console itself stores
 * titles in and means nothing to someone looking for a game by its name. The
 * grid is read, not searched, so it goes A to Z.
 *
 * The sort key is the text the card shows (`Title.name`, already reduced to
 * ASCII by title_clean() in store.c, or the title id when a title has no name
 * - the same fallback ui.c draws), and it is folded on the way past:
 *
 *   - case does not count: "Zelda" sorts with "apple", not before it
 *   - spaces and punctuation do not count: "God of War" is "godofwar" (so it
 *     comes before "Godzilla", where it would come after it as written), and
 *     "[PROTOTYPE2]" is "prototype2", under its letter and not under '['
 *   - digits are ordinary characters and come before letters: "13 Sentinels"
 *     before "3D Dot" (1 < 3 as text, not 3 < 13 as numbers) and both before
 *     "Assassin's Creed"
 *   - names that fold to the same key keep their written spelling as the next
 *     key ("Nioh 2" before "Nioh2", the space being the smaller byte) and the
 *     title id as the last one, so two titles never compare equal
 *
 * The folding is done on the fly - no buffers, no allocation - so it can run
 * inside the insertion sort over 512 titles as it stands.
 */

/* The next character of the sort key at *i, 0 at the end of the string:
 * lowercase, letters and digits only. */
static int key_char(const char *s, int *i)
{
	int c;

	while (s[*i] != 0) {
		c = (unsigned char)s[*i];
		(*i)++;
		if (c >= 'A' && c <= 'Z')
			return c - 'A' + 'a';
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			return c;
	}
	return 0;
}

/* The folded keys, compared - 0 when the two names fold to the same string. */
static int key_cmp(const char *a, const char *b)
{
	int ia = 0, ib = 0;

	for (;;) {
		int ca = key_char(a, &ia);
		int cb = key_char(b, &ib);

		if (ca != cb)
			return ca < cb ? -1 : 1;    /* 0 (end of key) loses: shorter first */
		if (ca == 0)
			return 0;
	}
}

/* The names as written, ASCII case ignored - the tie-break for two names that
 * fold to the same key. */
static int text_cmp(const char *a, const char *b)
{
	for (;;) {
		int ca = (unsigned char)*a++;
		int cb = (unsigned char)*b++;

		if (ca >= 'A' && ca <= 'Z')
			ca += 'a' - 'A';
		if (cb >= 'A' && cb <= 'Z')
			cb += 'a' - 'A';
		if (ca != cb)
			return ca < cb ? -1 : 1;
		if (ca == 0)
			return 0;
	}
}

int order_cmp(const Title *a, const Title *b)
{
	const char *ka = a->name[0] != 0 ? a->name : a->tid;
	const char *kb = b->name[0] != 0 ? b->name : b->tid;
	int         r = key_cmp(ka, kb);

	if (r == 0)
		r = text_cmp(ka, kb);
	if (r == 0)
		r = text_cmp(a->tid, b->tid);
	return r;
}
