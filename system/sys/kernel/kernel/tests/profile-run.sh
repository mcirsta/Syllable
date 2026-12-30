# Called over the serial port after typing the test user's password.
set -e
cd /home
n=0
while [ ! -s syllable/ready ]; do
    n=$((n+1))
    [ "$n" -lt 30 ] || exit 1
    sleep 1
done
cd syllable
echo profile "$(cat /etc/cpu-profile)"
echo session "$(cat start)" "$(cat ready)"
sleep 3
echo idle "$(/boot/stamp stamp)"
/boot/appbench aterm application/x-vnd.KHS-aterm
sleep 1
/boot/appbench FileBrowser application/x-vnd.syllable-FileBrowser
sleep 1
/boot/appbench aedit application/x-aedit
sleep 1
for cpu in "$1" "$2"; do
    echo client "$cpu"
    /boot/$cpu-renderer
    /boot/$cpu-jpeg
    for test in cpubench workbench simdbench; do
        /boot/$cpu-$test "$3"
    done
    /boot/$cpu-drawbench "$3" profile
done
echo profile-complete
