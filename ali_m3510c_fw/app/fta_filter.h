/* Free-to-air filtering and the scrambled-channel policy.
 *
 * Two separate ideas, deliberately kept apart:
 *   - a *view filter* hides scrambled entries from the channel list while the
 *     user asks for FTA only;
 *   - a *purge* deletes them from the database on request.
 * Conflating the two is how people lose channels they paid for.
 */
#ifndef FTA_FILTER_H
#define FTA_FILTER_H

#include <stdint.h>
#include "app/flash_db.h"

typedef struct {
    uint8_t  fta_only;          /* view filter active            */
    uint16_t visible;           /* count passing the filter      */
    uint16_t hidden;
} fta_filter_t;

void fta_init(fta_filter_t *f, int fta_only);
int  fta_visible(const fta_filter_t *f, const channel_record_t *ch);
int  fta_next(const fta_filter_t *f, int cur, int dir);        /* filtered zap  */
int  fta_purge_scrambled(void);                                /* returns removed */
uint16_t fta_count(fta_filter_t *f);   /* also refreshes the visible/hidden cache */
const char *fta_describe(const fta_filter_t *f);

#endif /* FTA_FILTER_H */
