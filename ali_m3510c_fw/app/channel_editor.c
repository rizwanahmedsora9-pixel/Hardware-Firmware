#include "app/channel_editor.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static int valid(int idx)
{
    return idx >= 0 && idx < (int)g_db.num_channels;
}

int ce_rename(int idx, const char *name)
{
    if (!valid(idx) || !name) return -1;
    memset(g_db.channels[idx].name, 0, CH_NAME_LEN);
    size_t n = strlen(name);
    if (n >= CH_NAME_LEN) n = CH_NAME_LEN - 1;
    memcpy(g_db.channels[idx].name, name, n);
    return 0;
}

int ce_swap(int a, int b)
{
    if (!valid(a) || !valid(b)) return -1;
    if (a == b) return 0;
    channel_record_t t = g_db.channels[a];
    g_db.channels[a] = g_db.channels[b];
    g_db.channels[b] = t;
    /* Keep the "last watched" pointer pointing at the same *channel*. */
    if (g_db.last_channel == a) g_db.last_channel = (uint16_t)b;
    else if (g_db.last_channel == b) g_db.last_channel = (uint16_t)a;
    return 0;
}

int ce_move(int from, int to)
{
    if (!valid(from) || to < 0 || to >= (int)g_db.num_channels) return -1;
    if (from == to) return 0;

    channel_record_t ch = g_db.channels[from];
    if (from < to) {
        memmove(&g_db.channels[from], &g_db.channels[from + 1],
                sizeof(channel_record_t) * (size_t)(to - from));
    } else {
        memmove(&g_db.channels[to + 1], &g_db.channels[to],
                sizeof(channel_record_t) * (size_t)(from - to));
    }
    g_db.channels[to] = ch;

    if (g_db.last_channel == from) g_db.last_channel = (uint16_t)to;
    else if (from < to && g_db.last_channel > from && g_db.last_channel <= to)
        g_db.last_channel--;
    else if (from > to && g_db.last_channel >= to && g_db.last_channel < from)
        g_db.last_channel++;
    return 0;
}

int ce_delete(int idx)
{
    if (!valid(idx)) return -1;
    uint16_t n = g_db.num_channels;
    memmove(&g_db.channels[idx], &g_db.channels[idx + 1],
            sizeof(channel_record_t) * (size_t)(n - 1 - idx));
    memset(&g_db.channels[n - 1], 0, sizeof(channel_record_t));
    g_db.num_channels = (uint16_t)(n - 1);
    if (g_db.num_channels == 0) g_db.last_channel = 0;
    else if (g_db.last_channel >= g_db.num_channels) g_db.last_channel = 0;
    return 0;
}

int ce_delete_all(void)
{
    memset(g_db.channels, 0, sizeof g_db.channels);
    g_db.num_channels = 0;
    g_db.last_channel = 0;
    return 0;
}

int ce_set_favorite(int idx, int on)
{
    if (!valid(idx)) return -1;
    if (on) {
        g_db.channels[idx].flags |= CH_FLAG_FAVORITE;
        if (!g_db.channels[idx].fav_no) {
            /* Assign the lowest unused slot so favourites keep a stable order. */
            for (uint8_t f = 1; f < 32; f++) {
                int used = 0;
                for (uint16_t i = 0; i < g_db.num_channels; i++)
                    if (g_db.channels[i].fav_no == f) { used = 1; break; }
                if (!used) { g_db.channels[idx].fav_no = f; break; }
            }
        }
    } else {
        g_db.channels[idx].flags &= (uint8_t)~CH_FLAG_FAVORITE;
        g_db.channels[idx].fav_no = 0;
    }
    return 0;
}

int ce_set_fav_number(int idx, uint8_t fav_no)
{
    if (!valid(idx)) return -1;
    if (fav_no == 0) return ce_set_favorite(idx, 0);
    for (uint16_t i = 0; i < g_db.num_channels; i++)
        if (i != (uint16_t)idx && g_db.channels[i].fav_no == fav_no)
            g_db.channels[i].fav_no = 0;          /* number moved, not duplicated */
    g_db.channels[idx].fav_no = fav_no;
    g_db.channels[idx].flags |= CH_FLAG_FAVORITE;
    return 0;
}

int ce_set_locked(int idx, int on)
{
    if (!valid(idx)) return -1;
    if (on) g_db.channels[idx].flags |= CH_FLAG_LOCKED;
    else    g_db.channels[idx].flags &= (uint8_t)~CH_FLAG_LOCKED;
    return 0;
}

int ce_set_radio(int idx, int on)
{
    if (!valid(idx)) return -1;
    if (on) g_db.channels[idx].flags |= CH_FLAG_RADIO;
    else    g_db.channels[idx].flags &= (uint8_t)~CH_FLAG_RADIO;
    return 0;
}

int ce_move_to_sat(int idx, uint8_t new_tp_idx)
{
    if (!valid(idx) || new_tp_idx >= g_db.num_tps) return -1;
    g_db.channels[idx].tp_idx = new_tp_idx;
    return 0;
}

void ce_list(void)
{
    hal_printf("[ch] %u channels\n", (unsigned)g_db.num_channels);
    for (uint16_t i = 0; i < g_db.num_channels; i++) {
        const channel_record_t *c = &g_db.channels[i];
        const tp_record_t *t = (c->tp_idx < g_db.num_tps) ? &g_db.tps[c->tp_idx] : 0;
        char nm[CH_NAME_LEN + 1];
        size_t n = strnlen(c->name, CH_NAME_LEN);
        memcpy(nm, c->name, n);
        nm[n] = '\0';
        hal_printf("  %3u %c%c%c %-20s tp=%u %5u MHz %c  v=%04X a=%04X\n",
                   (unsigned)(i + 1),
                   (c->flags & CH_FLAG_SCRAMBLED) ? 'S' : 'F',
                   (c->flags & CH_FLAG_LOCKED) ? 'L' : '-',
                   (c->flags & CH_FLAG_FAVORITE) ? '*' : '-',
                   nm[0] ? nm : "?",
                   (unsigned)c->tp_idx,
                   t ? (unsigned)t->freq_mhz : 0u,
                   (t && t->pol) ? 'V' : 'H',
                   c->video_pid, c->audio_pid);
    }
}
