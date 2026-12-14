#!/bin/sh
# Makes OUT, the FAT disk of fat_names_test: four files, in this order, whose
# long names take 204, 304 and 604 bytes in UTF-8, the last two more than
# readdir()'s 255 and the third more than the driver's buffers once held,
# and after.txt. Each holds one letter, A to D.
#
#   make_fat_names.sh OUT
set -e
out=$1
dir=$(mktemp -d)
export LC_ALL=C.UTF-8
rm -f "$out"
mkfs.fat -C "$out" 4096 > /dev/null
put()
{
	printf '%s\n' "$2" > "$dir/f"
	mcopy -i "$out" "$dir/f" "::$1"
}
rep()
{
	s=
	i=0
	while [ $i -lt $2 ]
	do
		s="$s$1"
		i=$((i + 1))
	done
	printf '%s' "$s"
}
put "$(rep é 100).txt" A
put "$(rep 日 100).txt" B
put "$(rep 日 200).txt" C
put after.txt D
rm -rf "$dir"
