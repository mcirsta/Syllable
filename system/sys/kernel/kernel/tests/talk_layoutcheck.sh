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
done
# A second click on a green button closes both windows.
push 440 140
expect 'layout-end-42'
