#ifndef __F_INC_SYLLABLE_CALLS_H__
#define __F_INC_SYLLABLE_CALLS_H__

/* Syllable's own calls for the programs that have Linux's calls: those
 * Linux does not have, numbered from 4096 (syllable_calls.c). */

#ifdef SYLLABLE_SWAP_TEST
#define SYLLABLE_CALL_COUNT	40
#else
#define SYLLABLE_CALL_COUNT	39
#endif

extern const void *const g_apSyllableCalls[SYLLABLE_CALL_COUNT];

#endif	/* __F_INC_SYLLABLE_CALLS_H__ */
