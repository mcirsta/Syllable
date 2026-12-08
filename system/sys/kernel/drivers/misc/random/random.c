// Rudimentary /dev/random
// by Jonas Sundstrom, Kirilla.com
// 
// A mutation of Marcus Lundblad's /dev/random for BeOS
// and the AtheOS keyboard driver.
//
// Modified, fixed and extended by Kristian Van Der Vliet
// (vanders@users.sourceforge.net) for Syllable

#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/random.h>

static int random_open( void* node, uint32 flags, void** cookie )
{
	return( 0 );
}

static int random_close( void* node, void* cookie )
{
    return( 0 );
}


static int random_read( void* node, void* cookie, off_t pos, void* buf, size_t length )
{
	get_random_bytes( buf, length );
	return( length );
}


DeviceOperations_s random_ops = 
{
	random_open,
	random_close,
	NULL,		/* ioctl */
	random_read,
	NULL		/* write */
};

static int random_node = -1;
static int urandom_node = -1;

status_t device_init( int device_id )
{
	random_node = create_device_node( device_id, -1, "random", &random_ops, NULL );
	if( random_node < 0 )
		return( random_node );

	/* the same numbers under the other name programs look for */
	urandom_node = create_device_node( device_id, -1, "urandom", &random_ops, NULL );
	if( urandom_node < 0 )
	{
		delete_device_node( random_node );
		return( urandom_node );
	}
	return( 0 );
}

status_t device_uninit( int device_id )
{
	delete_device_node( urandom_node );
	return( delete_device_node( random_node ) );
}
