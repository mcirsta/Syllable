# Run by bash_test with our bash, built against musl. Each line of output is
# checked against bash_test.expect.

echo "version: ${BASH_VERSION%%.*}"

# variables, arithmetic, strings
name=Syllable
echo "string: ${name^^} ${name,,} ${#name} ${name/yll/YLL} ${name:2:3}"
echo "arithmetic: $(( 6 * 7 )) $(( 2 ** 10 )) $(( 17 % 5 ))"
printf 'printf: %05d %x %s\n' 42 255 done

# arrays
list=( one two three )
list+=( four )
declare -A colour=( [sky]=blue [grass]=green )
echo "array: ${#list[@]} ${list[2]} ${list[@]: -1} ${colour[grass]}"

# tests and patterns
[[ $name == S*e && $name =~ ^S(yl+)a ]] && echo "match: ${BASH_REMATCH[1]}"
shopt -s extglob
case abcabc in +(abc) ) echo "extglob: yes" ;; * ) echo "extglob: no" ;; esac
echo "braces:" {a,b}{1..3}

# functions, local variables, return values
add() { local sum=$(( $1 + $2 )); echo $sum; return 3; }
result=$( add 2 3 )
add 1 1 > /dev/null
echo "function: $result $?"

# pipes, loops, read
printf 'c\na\nb\n' | while read -r line; do printf '%s' "$line"; done | { read -r all; echo "pipe: $all"; }

# here-document and here-string
cat_lines() { local text; while read -r text; do echo "here: $text"; done; }
cat_lines <<END
document $name
END
read -r first rest <<< "one two three"
echo "here-string: $first / $rest"

# files and directories
dir=$( cd /tmp && pwd -P )/bash_test.$$	# /tmp is a symbolic link
mkdir "$dir" && cd "$dir" && [[ $PWD == "$dir" && $( pwd -P ) == "$dir" ]] && echo "directory: yes"
echo text > file.txt
echo more >> file.txt
[[ -f file.txt && -s file.txt && -r file.txt && ! -d file.txt && -d . ]] && echo "file tests: yes"
mapfile -t lines < file.txt
echo "mapfile: ${#lines[@]} ${lines[1]}"
mv file.txt other.txt
echo "glob:" *
rm other.txt 2>/dev/null || /bin/rm other.txt
cd / && rmdir "$dir" && [[ ! -e $dir ]] && echo "cleanup: yes"

# programs of the released system
echo "external: $( /bin/echo old program )"
/bin/false
echo "status: $?"

# background jobs, wait, signals
( exit 5 ) &
wait $!
echo "wait: $?"
trap 'echo "trap: USR1"' USR1
kill -USR1 $$
sleeper() { while :; do :; done; }
sleeper &
job=$!
kill -TERM $job
wait $job
echo "killed: $?"
trap 'echo "trap: exit"' EXIT

# the environment
echo "umask: $( umask )"
echo "type: $( type -t cd ) $( type -t add ) $( type -t /bin/echo )"
echo "user: ${UID:+set} $HOSTNAME"
(( SECONDS >= 0 && RANDOM >= 0 )) && echo "clock: yes"
