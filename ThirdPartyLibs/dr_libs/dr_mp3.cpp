// dr_mp3 0.7.4, upstream revision aec2dd20667f54acfdb66031217df6d240f56c52.
// https://github.com/mackron/dr_libs
//
// Local change: drmp3_init_internal asks for the 24 bytes of the LAME tag it reads, not 36.
// Upstream plays a tag in a shorter frame as audio.
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"