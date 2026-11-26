/* Sound names, shared by the firmware and the PC simulator. */

#include "audio.h"

const char *const audio_sound_names[SOUND_COUNT] = {
    [SOUND_CHIME]     = "chime",
    [SOUND_DING_DONG] = "ding-dong",
    [SOUND_BEEP]      = "beep",
    [SOUND_ARPEGGIO]  = "arpeggio",
    [SOUND_BELL]      = "bell",
};

const char *audio_sound_name(sound_id_t id)
{
    return (unsigned)id < SOUND_COUNT ? audio_sound_names[id] : "?";
}
