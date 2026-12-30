# Only on the disposable benchmark disk, before the first login.
set -e
[ "$0" = /boot/profile-setup ] && [ -x /boot/stamp ] && [ -f /boot/profile-run ] || exit 1
cd /usr/bin
[ ! -e desktop.real ]
mv desktop desktop.real
cat > desktop <<'EOF'
#!/bin/sh
set -e
dir="$HOME/Settings/Desktop/Startup"
mkdir -p "$dir"
echo '#!/bin/sh
/boot/stamp stamp > "$HOME/ready.tmp"
mv "$HOME/ready.tmp" "$HOME/ready"' > "$dir/measure"
chmod 755 "$dir/measure"
/boot/stamp stamp > "$HOME/start"
exec /usr/bin/desktop.real "$@"
EOF
chmod 755 desktop
echo setup-complete
