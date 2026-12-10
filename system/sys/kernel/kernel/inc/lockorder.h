/* Lock order checker (lockorder.c), built with -DSYLLABLE_LOCK_ORDER=ON. */

#ifndef __F_INC_LOCKORDER_H__
#define __F_INC_LOCKORDER_H__

#define LO_HELD		16	/* locks a thread holds at a time */
#define LO_READ		0x100	/* with the class: a read-write lock, for reading */

int lockorder_class( const char *pzName );
void lockorder_want( int nLock );
void lockorder_upgrade( int nLock );
void lockorder_got( int nLock );
void lockorder_put( int nLock );

#endif /* __F_INC_LOCKORDER_H__ */
