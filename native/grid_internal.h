#ifndef RDR_GRID_INTERNAL_H
#define RDR_GRID_INTERNAL_H

#include "update.h"

/* 002BA4D8, after computing the destination. Internal callers must validate
   the pool and detach this record before publishing its new membership. */
int grid_insert_detached(const UpdateBus *bus, uint32_t manager, uint32_t record,
                         uint32_t holder, uint32_t records, uint32_t heads,
                         uint32_t dest);
#endif
