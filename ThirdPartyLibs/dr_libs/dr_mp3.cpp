// dr_mp3 0.7.4, upstream revision aec2dd20667f54acfdb66031217df6d240f56c52.
// https://github.com/mackron/dr_libs
//
// Local changes, all marked "Local change" in dr_mp3.h, except where one only removes lines:
// - A Xing or Info tag may go on past the end of its frame, as in BASS.
//   Upstream plays such a frame as audio, and wants 36 bytes for the LAME tag, of which it reads 24.
// - It trims nothing if the tag's delay and padding are both 0, as BASS does.
//   Upstream drops the first 529 frames.
// - An MP3 frame that the end of the file cuts off, or whose data cannot be right, takes up its time in silence.
//   After damage, one header like the first one is enough to go on. Upstream drops such frames and wants several headers.
// - An MP3 frame takes up its time if its data starts in lost frames, and only the channels that need them are silent.
//   Upstream drops it.
// - The stream starts at its first MP3 frame, whatever junk is before it. Upstream plays a tag frame after junk as audio.
// - An APE tag is cut by the size at footer byte 12, plus 32 bytes if its flags announce a header.
//   As in BASS, only version 2000 counts. Upstream reads a reserved field, so it takes the tag for audio.
// - A Xing or Info tag is found right after the room for the side info, as LAME writes it and BASS reads it.
//   Upstream looks 2 bytes later if the frame has a CRC, and wants a valid side info.
// - A tag whose byte count is more than 1% off the size of the audio trims nothing and gives no length, as in BASS.
//   A tag of LAME 3 before 3.98 still trims if its count is too large, but gives no length either.
//   Upstream ignores the byte count.
// - The padding is trimmed from the real end of the audio, which reading and counting find by looking ahead.
//   Upstream trims at the tag's frame count, and nothing without one. Its count includes the padding.
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"