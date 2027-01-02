#ifndef RDR_SCENE_H
#define RDR_SCENE_H
#include "update.h"

/* A borrowed, stable, read-only guest address space, independent of the
   diagnostic scheduler's arena. Opaque result bytes must come from the caller. */
typedef struct {
    UpdateBus bus;
    uint32_t manager, exclude, flags[2], mask;
    uint16_t source26, caller2a;
    uint8_t source29;
} SceneSource;

typedef struct {
    int16_t bounds[4];
    float scale, margin, segment[6];
} SceneGrid;

int scene_grid_groups(const SceneGrid *grid, uint32_t rows[75]);
int scene_accept_object(const UpdateBus *bus, const uint32_t args[4], const float segment[6]);

/* Optional diagnostic observer. Events are provisional until the query
   returns. The observer must not change the source or any query inputs. */
typedef void (*SceneVisit)(void *state, const SceneCandidate *candidate,
                           uint32_t receiver, const float local[6], float limit,
                           const uint32_t counts[3], int accepted);

/* Sources, segments, remaining budget and output must be disjoint.
   The traversal spends budget even on failure. Only 1 publishes 44 bytes. */
int scene_resolve(const SceneSource *source, const float start[3], const float end[3],
                  uint32_t *budget, uint32_t output[11], SceneVisit visit, void *state);

/* 0031A814..0031A894. A different caller from array motion. At this
   return boundary the caller already subtracted the previous sample
   from the channel total. Only a successful update changes state. */
int scene_consume_result(uint32_t state[34], uint32_t channel, uint32_t sample,
                         int hit, float seconds);
#endif
