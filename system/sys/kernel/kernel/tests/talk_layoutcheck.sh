. "${talk%/*}/desktop.sh"
start_server
say '/boot/layoutcheck; echo layout-end-$((42+$?))\n'
expect 'layout pixels passed' 60
expect 'layout shown' 40
shows initial
for i in 0 1; do
	x=$((140 + 300 * i))
	is red "$x 140 30 20" "button missing after nested hide and show"
	push "$x" 140
	expect "click $i"
	point $((x + 80)) 170
	shows "clicked$i"
	is green "$x 140 30 20" "both invalidated halves should be green"
	is blue "$((x + 90)) 130 1 26" "clipped caret or saved pen missing"
	is blue "$((x + 85)) 160 55 1" "reversed horizontal line missing"
	is red "$((x + 91)) 130 8 26" "pixels next to the caret changed"
done
# A second click on a green button closes both windows.
push 440 140
expect 'layout-end-42'
