# Off-image only. Sourced by image_talk.sh on a disposable disk.
. "${talk%/*}/desktop.sh"
case "$VIDEO_MODE" in
    associations)
        again dlogin
        asks start
        keys "syllable"
        again registrar
        again Dock
        desktop session
        for ext in mp3 mp2 flac wav ogg oga opus mka mov mp4 m4v m4a mkv webm avi mpg mpeg ts mts m2ts; do
            say "touch /boot/file.$ext; USER=syllable /boot/desk type /boot/file.$ext\n"
            expect '/usr/bin/MediaPlayer' 15
        done
        ;;
    large)
        say 'mkdir /run/cd && mount -t iso9660 /dev/disk/ata/cdb/raw /run/cd && /boot/formats --large; echo large$((42+$?))\n'
        expect 'large42' 120
        ;;
    release)
        start_server
        say '/boot/playercheck --cycles && /boot/playercheck --release; echo release$((42+$?))\n'
        expect 'release42' 1200
        ;;
    stress)
        say '/boot/formats --extra && /boot/formatfast --extra && /boot/formats --queues; echo extra$((42+$?))\n'
        expect 'extra42' 300
        say '/boot/formats --profile && /boot/formatfast --profile; echo profile$((42+$?))\n'
        expect 'profile42' 240
        start_server
        say '/boot/playercheck --switch && /boot/playercheck --repeat && /boot/playercheck --sustained; echo stress$((42+$?))\n'
        expect 'stress42' 300
        ;;
esac
