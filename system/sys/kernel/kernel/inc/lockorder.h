/* Lock order checker (lockorder.c), built with -DSYLLABLE_LOCK_ORDER=ON. */

#ifndef __F_INC_LOCKORDER_H__
#define __F_INC_LOCKORDER_H__

#define LO_HELD		16	/* locks a thread holds at a time */

int lockorder_class( const char *pzName );
void lockorder_want( int nClass );
void lockorder_got( int nClass );
void lockorder_put( int nClass );

#endif /* __F_INC_LOCKORDER_H__ */
