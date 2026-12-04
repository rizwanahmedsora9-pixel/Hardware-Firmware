#include "app/fta_filter.h"
#include "os/libc_min.h"

void fta_init(fta_filter_t *f, int fta_only)
{
    if (!f) return;
    f->fta_only = fta_only ? 1u : 0u;
    f->visible = 0;
    f->hidden = 0;
    (void)fta_count(f);
}

int fta_visible(const fta_filter_t *f, const channel_record_t *ch)
{
    if (!ch) return 0;
    if (ch->flags & CH_FLAG_SCRAMBLED)
        return (!f || !f->fta_only) ? 1 : 0;
    return 1;
}

uint16_t fta_count(fta_filter_t *f)
{
    if (!f) return 0;
    uint16_t vis = 0, hid = 0;
    for (uint16_t i = 0; i < g_db.num_channels; i++) {
        if (fta_visible(f, &g_db.channels[i])) vis++; else hid++;
    }
    f->visible = vis;
    f->hidden = hid;
    return vis;
}

int fta_next(const fta_filter_t *f, int cur, int dir)
{
    uint16_t n = g_db.num_channels;
    if (n == 0) return -1;
    if (dir == 0) dir = 1;

    int idx = cur;
    for (uint16_t guard = 0; guard < n; guard++) {
        idx += (dir > 0) ? 1 : -1;
        if (idx < 0) idx = (int)n - 1;
        if (idx >= (int)n) idx = 0;
        const channel_record_t *ch = &g_db.channels[idx];
        if (!fta_visible(f, ch)) continue;
        if (ch->flags & CH_FLAG_LOCKED) continue;      /* parental lock */
        return idx;
    }
    return cur;
}

int fta_purge_scrambled(void)
{
    int removed = 0;
    uint16_t w = 0;
    for (uint16_t r = 0; r < g_db.num_channels; r++) {
        if (g_db.channels[r].flags & CH_FLAG_SCRAMBLED) { removed++; continue; }
        if (w != r) g_db.channels[w] = g_db.channels[r];
        w++;
    }
    if (removed) {
        memset(&g_db.channels[w], 0, sizeof g_db.channels[0] * (g_db.num_channels - w));
        g_db.num_channels = w;
        if (g_db.last_channel >= w) g_db.last_channel = 0;
    }
    return removed;
}

const char *fta_describe(const fta_filter_t *f)
{
    return (f && f->fta_only) ? "FTA only" : "all channels";
}
