/* sc.h -- SuperChinese pinyin input-method engine (stable module API).
 *
 * The dictionary is loaded once by the caller (the whole dict.bin into memory)
 * and handed to sc_open(); queries are then pure in-memory lookups.  All
 * output is caller-provided; the module allocates nothing.
 *
 * Entry order is the ABI (toolchain/abi/superchinese.json):
 *   0 sc_version  1 sc_open  2 sc_close  3 sc_query  4 sc_error
 */
#ifndef SC_H
#define SC_H

#define SC_ABI_MAJOR 1u
#define SC_ABI_MINOR 0u
#define SC_VER(maj, min) ((((unsigned)(maj)) << 16) | ((unsigned)(min) & 0xFFFFu))

#define SC_MAX_WORD 7          /* longest word in dict.bin */

typedef struct sc_cand {
    unsigned cp[SC_MAX_WORD + 1];   /* UTF-32 codepoints, 0-terminated */
    unsigned char len;              /* number of characters               */
    unsigned char consumed;         /* pinyin chars this candidate eats   */
} sc_cand;

/* Entry 0.  Returns (major << 16) | minor. */
unsigned sc_version(void);

/* Entry 1.  Validate dict.bin and remember it.  The buffer must stay valid
 * until sc_close().  Returns 0 on success, negative on failure. */
int sc_open(const void *dict, unsigned size);

/* Entry 2.  Drop the dictionary reference. */
void sc_close(void);

/* Entry 3.  Query `pinyin` (lowercase letters, optional spaces).  Writes up to
 * `max` candidates and returns how many were written.  Spaces force syllable
 * boundaries; every token must then be a complete syllable. */
int sc_query(const char *pinyin, sc_cand *out, int max);

/* Entry 4.  Last error text ("" when there is none). */
const char *sc_error(void);

#endif
