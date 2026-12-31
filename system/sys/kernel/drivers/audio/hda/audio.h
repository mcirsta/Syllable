/* HDA stream operations. Included from hda.h after the stream types. */
status_t hda_start( void* pDriverData );
void hda_stop( void* pDriverData );
void hda_clear( HDAStream_s *s );
int hda_reset_pcm( HDAStream_s *s, int channels, int rate );
HDAPosition_s hda_position( HDAStream_s *s );
void hda_pcm_interrupt( HDAStream_s *s );
int hda_pcm_write( HDAStream_s *s, const uint8 *data, size_t size );
int hda_drain( HDAStream_s *s );
status_t hda_set_format( HDAAudioDriver_s* psDriver, HDAStream_s* psStream, int nChannels, int nSampleRate, int nResolution );
