#ifndef RDR_UPDATE_H
#define RDR_UPDATE_H

#include <stdint.h>

/* Guest addresses stay 32-bit. Only the host owns pointers and callbacks. */
typedef struct {
    void *state;
    int (*load)(void *state, uint32_t address, unsigned width, uint32_t *value);
    int (*dispatch)(void *state, uint32_t target, uint32_t object, uint32_t argument);
    int (*store_word)(void *state, uint32_t address, uint32_t value);
    int (*store_small)(void *state, uint32_t address, unsigned width, uint32_t value);
} UpdateBus;

/* Return zero on unmapped memory, rejected dispatch, or exhausted budget.
   Recursive callbacks must share the same remaining node budget. */
int update_children(const UpdateBus *bus, uint32_t owner, uint32_t *remaining);
int update_records(const UpdateBus *bus, uint32_t manager, uint32_t *remaining);
int update_registered(const UpdateBus *bus, uint32_t wrapper);
int queue_update(const UpdateBus *bus, uint32_t wrapper);
int update_record(const UpdateBus *bus, uint32_t manager, uint32_t record);
int grid_destination(const UpdateBus *bus, uint32_t manager, uint32_t object, uint32_t *group);
int snapshot_transform(const UpdateBus *bus, uint32_t object);
/* Slot +0x24 receives the float delta's bit pattern as dispatch argument. */
int step_body(const UpdateBus *bus, uint32_t body, float seconds);
int integrate_body(const UpdateBus *bus, uint32_t body, float seconds);
/* Checked boundaries for the four recovered derived-body services. They do
   not select scheduling or perform unresolved effect/collision work. */
int service_angular_cap(const UpdateBus *bus, uint32_t body);
int service_linear_cap(const UpdateBus *bus, uint32_t body);
int service_rotation(const UpdateBus *bus, uint32_t body, const float delta[3]);
int service_reset(const UpdateBus *bus, uint32_t body);
/* Execute the active derived-body path through velocity/momentum updates, but
   stop before the first unresolved platform service.  The returned target is
   one of the recovered EE service addresses, or zero when the body is
   inactive. */
int step_derived_pre_service(const UpdateBus *bus, uint32_t body, float seconds,
                             uint32_t *next_service);
int transform_point(const UpdateBus *bus, uint32_t shape, uint32_t matrix, float out[3]);
int attach_child(const UpdateBus *bus, uint32_t owner, uint32_t node, uint32_t budget);
int take_record(const UpdateBus *bus, uint32_t manager, uint32_t capacity, uint32_t *record);
/* Host allocation bounds for the tag 1/5 paths of 002B9DC8. The caller
   owns stable, disjoint storage and must discard state on a failed write. */
typedef struct {
    uint32_t records, links, keys, groups;
} RecordLimits;
int release_record(const UpdateBus *bus, uint32_t manager, uint32_t key,
                   const RecordLimits *limits);
/* Manager slots +40 and +3C. Preserve the allocated record and its key.
   Parking requires tag 1; grid reinsertion also accepts tag 5 outside
   group 1. Reject unsupported states before committing staged writes. */
typedef enum { RECORD_GROUP_ONE=1, RECORD_GRID=2 } RecordPlacement;
int place_record(const UpdateBus *bus, uint32_t manager, uint32_t key,
                 RecordPlacement placement, const RecordLimits *limits);
/* 002B2E68: report the EE predicate separately from bus success. */
int object_state_test(const UpdateBus *bus, uint32_t object, int *result);
/* 002BB738 for an already bound external holder. A successful empty-pool
   result sets *key to UINT16_MAX. force_group_one models a nonzero a2. */
int register_holder(const UpdateBus *bus, uint32_t manager, uint32_t holder,
                    int force_group_one, const RecordLimits *limits, uint32_t *key);
/* One 0046E9F8 iteration. Counts are host allocation bounds, including the
   optional 0xB0-byte named nodes and their 48-byte pose array. The caller
   reserves a fresh, disjoint 0x90-byte block for the allocation branch.
   All reads must be stable, including
   globals. Discard state if a bus store fails during commit. */
typedef struct {
    RecordLimits pools;
    uint32_t entries, definitions, nodes, poses;
} EntryLimits;
typedef enum {
    ENTRY_ERROR, ENTRY_POSE_ONLY, ENTRY_REPLACED
} EntryResult;
EntryResult update_holder_entry(const UpdateBus *bus, uint32_t owner, uint32_t index,
                                uint32_t fresh_holder, const EntryLimits *limits);
/* 0050EA80 owner, 0046D69C..0046D764. The caller supplies the previously
   prepared name (NUL within 32 bytes). No name parsing or allocation here. */
int setup_record_owner(const UpdateBus *bus, uint32_t owner, uint32_t name,
                       const EntryLimits *limits);
/* 0046D780 and 0046D5E0. A non-null +C0 must be the owner's bound
   0x80-byte block with pose destination owner+0x60. */
int restore_owner_record(const UpdateBus *bus, uint32_t owner, const RecordLimits *limits);
int activate_record_owner(const UpdateBus *bus, uint32_t owner, const RecordLimits *limits);
/* 004539EC..00453A40, after array sizing and before the name is freed.
   The host owns the names, both pre-sized arrays and a fresh disjoint
   20-byte callback allocation. Only an empty destination is supported. */
int link_entry_owner(const UpdateBus *bus, uint32_t entry, uint32_t slot,
                     uint32_t owner_capacity, uint32_t registry_capacity, uint32_t callback);
/* One 00454318 iteration on the 0050E298 manager. The host supplies the
   source identities, a fresh disjoint 0x80-byte allocation and a separate
   48-byte result of the unresolved 00147730/00144850 pose operations.
   All pointers are guest addresses. Storage must stay stable and disjoint. */
typedef struct {
    uint32_t entries, owners;
    uint32_t owner, entry_pose, composed_pose, fresh;
} OwnerActivation;
int activate_entry_owner(const UpdateBus *bus, uint32_t gameplay, uint32_t entry_index,
                         uint32_t owner_index, const OwnerActivation *input,
                         const RecordLimits *limits);
/* 0050EA80 +0C with no +B0 parent. Does not select a frame schedule. */
int update_record_owner(const UpdateBus *bus, uint32_t owner);
/* Read one 00456FA4 dispatch, stopping before either motion routine.
   The last word is an a1 pose address or f12 delta bits, per target. */
typedef struct {
    uint32_t target, block, argument;
} OwnerMotion;
int record_owner_motion(const UpdateBus *bus, uint32_t entry, uint32_t slot,
                        uint32_t owner_capacity, OwnerMotion *request);
int init_object(const UpdateBus *bus, uint32_t object);
int init_body(const UpdateBus *bus, uint32_t body);
int bind_holder(const UpdateBus *bus, uint32_t holder, uint32_t object, uint32_t body);
int step_holder(const UpdateBus *bus, uint32_t holder);
int apply_pad(const UpdateBus *bus, uint32_t record, const uint8_t *packet, unsigned size);

/* Boundaries of the movement-query and effect calls in 00468B18.
   Query returns -1 on failure, 0 on miss and 1 on hit. */
typedef struct {
    int (*query)(void *state, uint32_t manager, uint32_t target,
                 const float start[3], const float end[3], float hit[3]);
    int (*impact)(void *state, const float hit[3]);
    int (*center)(void *state, uint32_t owner, const float position[3]);
} MotionHooks;
int schedule_motion(const UpdateBus *bus, uint32_t owner, uint32_t *budget, const MotionHooks *hooks);

/* Local geometry helpers, independent of the runtime query proxy.
   -1: rejected input or exhausted budget. Output is written only on 1.
   Start leaf: 0 means outside the root; the segment may still enter it. */
int geometry_start_leaf(const UpdateBus *bus, uint32_t root, const float point[3],
                        uint32_t *budget, uint32_t *leaf);
/* Host fields corresponding to result +04, +10, +1C, +20 and +28.
   Supply the final triangle code and scratch floats +64/+68 from 001A2720.
   0 means the face was rejected. The caller owns the +24 index. */
typedef struct {
    float point[3], vector[3], fraction, scalar;
    uint32_t flag;
} GeometryResult;
int geometry_face_result(const float start[3], const float end[3], const float face[3],
                         float limit, uint32_t code, float scalar, float t,
                         GeometryResult *out);

/* 002BF168 (manager table slot +0E4). The loop is translated; the services
   whose bodies are not recovered are required host hooks. A missing hook,
   a failing hook, malformed guest data or an exhausted budget returns -1
   without a published result being reported. Returns 0 for a valid miss and
   1 only when the published output word is nonzero after the final service.
   Out is at least 0x20 guest bytes: +00 published object, +1C limit.
   `mask` is the caller's t2 byte. One budget unit is charged per enumerate
   call, including the final end probe. */
typedef struct { uint32_t list, index, object; } SceneCandidate;
typedef struct {
    /* Manager slot +110 after the state clears and output resets. */
    int (*prepare)(void *state, uint32_t manager, const float start[3], const float end[3]);
    /* 002BD528, 002B8118, 002B80B0 and 002B8180. Yield the next candidate
       (1), report the end (0) or fail (-1). Shares the query budget. */
    int (*enumerate)(void *state, uint32_t manager, uint32_t mask, uint32_t *budget,
                     SceneCandidate *candidate);
    /* Receiver slot +58 (002ACA90) in the object frame. result.fraction
       already holds the limit, as 002ACAE0 stores it. Nonzero means accepted
       with a finite fraction in [0,1] not above the limit. */
    int (*narrow)(void *state, uint32_t object, uint32_t receiver,
                  const float local_start[3], const float local_end[3],
                  float limit, GeometryResult *result);
    /* 00472A70 with (out, object, result). The next candidate receives the
       limit reloaded from out+1C. */
    int (*publish)(void *state, uint32_t out, uint32_t object,
                   const GeometryResult *result);
    /* Manager slot +10C after each publication. */
    int (*notify)(void *state, uint32_t manager, uint32_t list, uint32_t index);
    /* 004728C0(out, published+16) when the published word is nonzero. */
    int (*post)(void *state, uint32_t out, uint32_t published);
    /* Manager slot +0B8 before the result word is read. */
    int (*finish)(void *state, uint32_t manager);
} SceneQueryHooks;
int scene_query(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                const float start[3], const float end[3], uint32_t out,
                uint32_t *budget, const SceneQueryHooks *hooks);
/* Default publication: out+00 = object (the published word observed at
   002BF534) and out+1C = fraction (inferred; see the scene query notes).
   Zero on a failed or invalid store. */
int scene_publish(const UpdateBus *bus, uint32_t out, uint32_t object,
                  const GeometryResult *result);

typedef struct {
    float seconds;
    float reciprocal;
    uint32_t iterations;
} UpdateClock;

/* Final stage only. Input delta is already selected/scaled by the caller. */
int finish_clock(UpdateClock *clock, float minimum, float maximum);

#endif
