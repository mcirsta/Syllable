#ifndef __F_KERNEL_DEBUGCHECK_H__
#define __F_KERNEL_DEBUGCHECK_H__

/*
 * Checks of timing and context that only Debug builds have (owner,
 * 2026-12-14; kernel/debugcheck.c). Without SYLLABLE_DEBUG_CHECKS they are
 * empty and cost nothing.
 */

#ifdef SYLLABLE_DEBUG_CHECKS
void debug_might_sleep( const char *pzWhat, bool bInterruptsOffOk );
void debug_delay_point( void );
int debug_delays_done( void );
void debug_sleep_checks_off( void );
void debug_report_begin( void );
void debug_report_end( void );
#else
static inline void debug_might_sleep( const char *pzWhat, bool bInterruptsOffOk ) {}
static inline void debug_delay_point( void ) {}
static inline void debug_sleep_checks_off( void ) {}
static inline void debug_report_begin( void ) {}
static inline void debug_report_end( void ) {}
#endif

#endif /* __F_KERNEL_DEBUGCHECK_H__ */
