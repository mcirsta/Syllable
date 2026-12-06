# Runs inside Syllable, from the test hook (docs/milestone-1.md), in the
# shell of the released system. It puts our bash on the first serial port,
# where serial_talk.sh types at it from outside QEMU.
echo "TEST BEGIN"
/test/console /dev/misc/com/1 /test/bash < /dev/null > /dev/null 2>&1
echo "bash ended $?"
echo "TEST END"
