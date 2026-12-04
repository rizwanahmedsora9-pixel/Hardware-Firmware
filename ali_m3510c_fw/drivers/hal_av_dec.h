/* Audio/video decoder control: PID assignment, start/stop, volume, aspect.
 *
 * TRUTH LEVEL: the API surface and the freeze detection are real; the register
 * offsets at 0xB8006000 are the specification's. Nothing here retries blindly —
 * every wait is bounded, and a failed start leaves the pipeline stopped instead
 * of half-open. */
#ifndef HAL_AV_DEC_H
#define HAL_AV_DEC_H

#include <stdint.h>

#define AVDEC_BASE              0xB8006000UL
#define AVDEC_CTRL              (AVDEC_BASE + 0x00UL)
#define AVDEC_STATUS            (AVDEC_BASE + 0x04UL)
#define AVDEC_VID_PID           (AVDEC_BASE + 0x08UL)
#define AVDEC_AUD_PID           (AVDEC_BASE + 0x0CUL)
#define AVDEC_PCR_PID           (AVDEC_BASE + 0x10UL)
#define AVDEC_STREAM_TYPE       (AVDEC_BASE + 0x14UL)
#define AVDEC_VOLUME            (AVDEC_BASE + 0x18UL)
#define AVDEC_ASPECT            (AVDEC_BASE + 0x1CUL)
#define AVDEC_FRAME_COUNT       (AVDEC_BASE + 0x20UL)

#define AVDEC_CTRL_RUN          0x00000001u
#define AVDEC_CTRL_MUTE         0x00000002u
#define AVDEC_STAT_VSYNC        0x00000001u
#define AVDEC_STAT_AUDIO        0x00000002u
#define AVDEC_STAT_VIDEO_LOCK   0x00000004u

#define ASPECT_4_3              0u
#define ASPECT_16_9            1u
#define ASPECT_LETTERBOX       2u
#define ASPECT_PANSCAN         3u

typedef struct {
    uint8_t  running;
    uint8_t  video_locked;
    uint8_t  audio_locked;
    uint8_t  muted;
    uint8_t  volume;
    uint16_t video_pid;
    uint16_t audio_pid;
    uint32_t frames;
    uint8_t  frozen;            /* frame counter stopped advancing */
} avdec_status_t;

int  avdec_init(void);
int  avdec_start(uint16_t vpid, uint16_t apid, uint16_t pcr_pid,
                 uint8_t video_type, uint8_t audio_type);
int  avdec_stop(void);
int  avdec_set_volume(uint8_t vol_0_100);
int  avdec_mute(int on);
int  avdec_set_aspect(uint8_t mode);
int  avdec_set_audio_track(uint8_t index);
int  avdec_status(avdec_status_t *st);
int  avdec_watchdog(void);      /* 0 = healthy, 1 = frozen frames detected */

#endif /* HAL_AV_DEC_H */
