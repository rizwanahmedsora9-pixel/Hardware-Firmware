/* Channel list editing: rename, reorder, delete, favourite, lock.
 *
 * Every operation works inside the fixed 1000-entry array, so deleting means
 * compacting (memmove) and inserting means making room. All of it is bounded and
 * none of it can leave num_channels pointing past a hole.
 */
#ifndef CHANNEL_EDITOR_H
#define CHANNEL_EDITOR_H

#include <stdint.h>
#include "app/flash_db.h"

int  ce_rename(int idx, const char *name);
int  ce_move(int from, int to);              /* list reorder, not physical order */
int  ce_delete(int idx);
int  ce_delete_all(void);
int  ce_set_favorite(int idx, int on);
int  ce_set_fav_number(int idx, uint8_t fav_no);
int  ce_set_locked(int idx, int on);
int  ce_set_radio(int idx, int on);
int  ce_move_to_sat(int idx, uint8_t new_tp_idx);
int  ce_swap(int a, int b);
void ce_list(void);                          /* console dump for bring-up */

#endif /* CHANNEL_EDITOR_H */
