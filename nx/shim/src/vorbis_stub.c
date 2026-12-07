// Ogg Vorbis stubs: no decoder is linked on Switch, so every .ogg open fails and audio.c falls back
// to the game's WAV/.www paths.
#include <vorbis/vorbisfile.h>

int ov_fopen(const char *path, OggVorbis_File *vf) {
    (void)path;
    (void)vf;
    return -1;
}
vorbis_info *ov_info(OggVorbis_File *vf, int link) {
    (void)vf;
    (void)link;
    return 0;
}
ogg_int64_t ov_pcm_total(OggVorbis_File *vf, int i) {
    (void)vf;
    (void)i;
    return 0;
}
int ov_clear(OggVorbis_File *vf) {
    (void)vf;
    return 0;
}
int ov_pcm_seek(OggVorbis_File *vf, ogg_int64_t pos) {
    (void)vf;
    (void)pos;
    return -1;
}
long ov_read(OggVorbis_File *vf, char *buffer, int length, int bigendianp, int word, int sgned, int *bitstream) {
    (void)vf;
    (void)buffer;
    (void)length;
    (void)bigendianp;
    (void)word;
    (void)sgned;
    if (bitstream) *bitstream = 0;
    return 0;
}
