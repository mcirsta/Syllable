# Two applications use the same server. Only a published icon crosses the boundary.
. "${talk%/*}/desktop.sh"
start_server
say '/boot/bitmap_access && echo access$((1+1))\n'
expect 'access2' 40
