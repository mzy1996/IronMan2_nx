// Minimal Ogg Vorbis surface.  The Switch port has no libvorbis in devkitPro portlibs, so .ogg music
// is reported as unavailable; the game then uses its own IMA ADPCM .www / WAV assets.
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct {
    int channels;
    long rate;
} vorbis_info;

typedef struct {
    int unused;
} OggVorbis_File;

typedef long long ogg_int64_t;

int ov_fopen(const char *path, OggVorbis_File *vf);
vorbis_info *ov_info(OggVorbis_File *vf, int link);
ogg_int64_t ov_pcm_total(OggVorbis_File *vf, int i);
int ov_clear(OggVorbis_File *vf);
int ov_pcm_seek(OggVorbis_File *vf, ogg_int64_t pos);
long ov_read(OggVorbis_File *vf, char *buffer, int length, int bigendianp, int word, int sgned, int *bitstream);
