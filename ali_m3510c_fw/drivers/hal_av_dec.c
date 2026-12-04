#include "drivers/hal_av_dec.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

#define START_TIMEOUT_MS    300u
#define FREEZE_LIMIT        120u        /* consecutive polls with no new frame */

static uint8_t  s_running;
static uint8_t  s_volume = 60;
static uint8_t  s_muted;
static uint32_t s_last_frames;
static uint16_t s_freeze_hits;

int avdec_init(void)
{
    s_running = 0;
    s_muted = 0;
    s_last_frames = 0;
    s_freeze_hits = 0;
    REG32(AVDEC_CTRL) = 0;
    REG32(AVDEC_VOLUME) = s_volume;
    return 0;
}

int avdec_start(uint16_t vpid, uint16_t apid, uint16_t pcr_pid,
                uint8_t video_type, uint8_t audio_type)
{
    if (vpid == 0x1FFFu && apid == 0x1FFFu) return -1;   /* nothing to decode */

    avdec_stop();

    REG32(AVDEC_VID_PID) = vpid;
    REG32(AVDEC_AUD_PID) = apid;
    REG32(AVDEC_PCR_PID) = pcr_pid;
    REG32(AVDEC_STREAM_TYPE) = ((uint32_t)video_type << 8) | audio_type;
    REG32(AVDEC_VOLUME) = s_volume;
    REG32(AVDEC_CTRL) = AVDEC_CTRL_RUN | (s_muted ? AVDEC_CTRL_MUTE : 0u);

    uint32_t t0 = hal_millis();
    while ((hal_millis() - t0) < START_TIMEOUT_MS) {
        if (REG32(AVDEC_STATUS) & AVDEC_STAT_VSYNC) {
            s_running = 1;
            s_last_frames = REG32(AVDEC_FRAME_COUNT);
            s_freeze_hits = 0;
            return 0;
        }
        hal_delay_ms(5);
    }

    /* No vsync: either the mapping is wrong or the stream is absent. Stop
     * cleanly so the caller sees a black screen, not a stuck decoder. */
    avdec_stop();
    return -2;
}

int avdec_stop(void)
{
    REG32(AVDEC_CTRL) = 0;
    s_running = 0;
    return 0;
}

int avdec_set_volume(uint8_t vol_0_100)
{
    if (vol_0_100 > 100) vol_0_100 = 100;
    s_volume = vol_0_100;
    REG32(AVDEC_VOLUME) = vol_0_100;
    return 0;
}

int avdec_mute(int on)
{
    s_muted = on ? 1u : 0u;
    uint32_t v = REG32(AVDEC_CTRL);
    REG32(AVDEC_CTRL) = on ? (v | AVDEC_CTRL_MUTE) : (v & ~AVDEC_CTRL_MUTE);
    return 0;
}

int avdec_set_aspect(uint8_t mode)
{
    if (mode > ASPECT_PANSCAN) return -1;
    REG32(AVDEC_ASPECT) = mode;
    return 0;
}

int avdec_set_audio_track(uint8_t index)
{
    /* Track selection is a PID swap; the caller supplies the new audio PID via
     * avdec_start() only when the stream actually changes. Here we only record
     * the index for the UI. */
    return (index < 8) ? 0 : -1;
}

int avdec_status(avdec_status_t *st)
{
    if (!st) return -1;
    uint32_t s = REG32(AVDEC_STATUS);
    memset(st, 0, sizeof *st);
    st->running      = s_running;
    st->video_locked = (uint8_t)((s & AVDEC_STAT_VIDEO_LOCK) ? 1 : 0);
    st->audio_locked = (uint8_t)((s & AVDEC_STAT_AUDIO) ? 1 : 0);
    st->muted        = s_muted;
    st->volume       = s_volume;
    st->video_pid    = (uint16_t)(REG32(AVDEC_VID_PID) & 0x1FFFu);
    st->audio_pid    = (uint16_t)(REG32(AVDEC_AUD_PID) & 0x1FFFu);
    st->frames       = REG32(AVDEC_FRAME_COUNT);
    st->frozen       = (uint8_t)(s_freeze_hits >= FREEZE_LIMIT ? 1 : 0);
    return 0;
}

int avdec_watchdog(void)
{
    if (!s_running) return 0;
    uint32_t now = REG32(AVDEC_FRAME_COUNT);
    if (now == s_last_frames) {
        if (s_freeze_hits < 0xFFFFu) s_freeze_hits++;
    } else {
        s_last_frames = now;
        s_freeze_hits = 0;
    }
    return (s_freeze_hits >= FREEZE_LIMIT) ? 1 : 0;
}
