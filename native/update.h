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
/* 003EE270: isolated base-body replay only. No runtime scheduling policy. */
int step_body_partial(const UpdateBus *bus, uint32_t body, float seconds);
int integrate_body(const UpdateBus *bus, uint32_t body, float seconds);
/* Checked boundaries for the four recovered derived-body services. They do
   not select scheduling or perform unresolved effect/collision work. */
int service_angular_cap(const UpdateBus *bus, uint32_t body);
int service_linear_cap(const UpdateBus *bus, uint32_t body);
int service_rotation(const UpdateBus *bus, uint32_t body, const float delta[3]);
int service_reset(const UpdateBus *bus, uint32_t body);
/* Both derived-body paths through velocity/momentum updates. Return the
   first angular cap, linear cap or reset target without executing it. */
int step_derived_pre_service(const UpdateBus *bus, uint32_t body, float seconds,
                             uint32_t *next_service);
/* Offline 0049BB30 replay. Reject linear motion and rotations requiring
   slot +50. Discard the working copy on failure. */
int step_derived_angular(const UpdateBus *bus, uint32_t body, float seconds,
                         float displacement[3]);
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
/* 00147730/001477C8. Four contiguous XYZ groups: basis, basis, basis,
   translation. Output is the transposed basis followed by -R^T*translation.
   The operation supports input == output and commits nothing on bad floats. */
int owner_pose_inverse(const float input[12], float output[12]);
int owner_pose_compose(const float left[12], const float right[12], float out[12]);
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
/* Returns the recovered copy length, or zero for a short/absent packet. */
unsigned pad_copy_size(const uint8_t *packet, unsigned size);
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
/* Host-only 002B1438 containment boundary. Inclusive bounds are tested on
   all axes; malformed or non-finite input returns -1. */
int geometry_box_contains(const UpdateBus *bus, uint32_t node, const float point[3]);
/* Host-only 002B1D88 exit-point boundary. The unresolved child selector
   remains an explicit host hook and is not connected to runtime traversal. */
typedef int (*GeometryChildSelect)(void *state, uint32_t root, const float point[3],
                                   uint32_t *child);
int geometry_next_child(const UpdateBus *bus, uint32_t root, uint32_t node,
                        const float delta[3], const float reciprocal[3],
                        const float point[3], float nudge, GeometryChildSelect select,
                        float exit_point[3], uint32_t *child);
/* 002B1D88: delta, reciprocal delta, origin, bias -> XYZ bits and leaf.
   The traversal budget is consumed on descent even if no leaf is returned. */
int geometry_advance_leaf(const UpdateBus *bus,uint32_t root,uint32_t current,
                          const float args[10],uint32_t *budget,uint32_t out[4]);
/* Inside or clipped start. The walker keeps the unbiased origin. Supply
   separate leaf, origin and budget storage. */
int geometry_segment_leaf(const UpdateBus *bus,uint32_t root,const float start[3],
                          const float end[3],float bias,uint32_t *budget,
                          uint32_t *leaf,float origin[3]);
/* Host-only 002ACA90 leaf-table boundary. Non-leaf, absent/empty table
   or disjoint endpoint envelope returns 0; malformed layout returns -1.
   On 1, out_indices contains eligible packed face indices, not confirmed hits. */
int geometry_leaf_entries(const UpdateBus *bus, uint32_t node,
                          const float start[3], const float end[3],
                          uint16_t *out_indices, uint16_t capacity,
                          uint16_t *out_count);
/* Checked host slab helper. This is a generic utility for the proven
   segment-versus-box portion of 002B1760; it does not select a tree child or
   synthesize the guest direction-table output. */
typedef struct {
    float entry, exit;
    float point[3];
} GeometryBoxHit;
int geometry_segment_box(const float lower[3], const float upper[3],
                          const float start[3], const float end[3],
                          GeometryBoxHit *out);
/* Host-only 002B1760 outside-start path. Publish clipped entry and outward
   plane direction together; an inside start has no entering plane. */
typedef struct {
    GeometryBoxHit box;
    float direction[3];
} GeometryEntry;
int geometry_outside_entry(const float lower[3], const float upper[3],
                           const float start[3], const float end[3], GeometryEntry *out);
/* Host-only 002BD528 category boundary. The callbacks own guest layout,
   object validity and quantized-index calculation; this function proves only
   the recovered ordering and predicate/post-filter sequencing. */
typedef enum {
    BROADPHASE_RECORD_HEAD0,
    BROADPHASE_RECORD_HEAD6,
    BROADPHASE_ARRAY_44,
    BROADPHASE_ARRAY_54,
    BROADPHASE_ARRAY_20
} BroadphaseSource;
typedef struct {
    int (*descriptor)(void *state, uint32_t manager, uint32_t group,
                      uint16_t heads[5]);
    int (*visit)(void *state, uint32_t manager, BroadphaseSource source,
                 uint16_t index, uint32_t *object, uint16_t *next,
                 uint16_t *quantized);
    int (*predicate)(void *state, uint32_t manager, uint32_t object);
    int (*post)(void *state, uint32_t manager, uint32_t object,
                uint32_t slot, uint16_t quantized);
} BroadphaseHooks;
int geometry_broadphase(const UpdateBus *bus, uint32_t manager,
                        uint32_t groups, uint32_t mask, uint32_t *budget,
                        const BroadphaseHooks *hooks, uint32_t *visited);
/* Host fields corresponding to result +04, +10, +1C, +20 and +28.
   Supply the final triangle code and scratch floats +64/+68 from 001A2720.
   0 means the face was rejected. scene_publish copies these fields to the
   output; the caller owns the output +24 index and +26 halfword. */
typedef struct {
    float point[3], vector[3], fraction, scalar;
    uint32_t flag;
} GeometryResult;
int geometry_face_result(const float start[3], const float end[3], const float face[3],
                         float limit, uint32_t code, float scalar, float t,
                         GeometryResult *out);

/* 001A2720: one 32-byte face, vertex_count packed 12-byte vertices.
   The host supplies 0014D6E0; return its code or -1. Only code 0 needs
   the signed end distance (sp+64) and fraction (sp+68). Output is
   committed only on a hit. */
typedef int (*TriangleTest)(void *state, const float start[3], const float end[3],
                            const float normal[3], const float vertices[3][3],
                            float *scalar, float *fraction);
int geometry_indexed_face(const UpdateBus *bus, uint32_t face, uint32_t vertices,
                          uint32_t vertex_count, const float start[3], const float end[3],
                          float limit, TriangleTest test, GeometryResult *out);
/* Generic checked host segment/triangle kernel kept separate from the
   recovered 0014D6E0 vector routine below. Zero is an intersection; nonzero
   values are local rejection classes (1 = outside, 2 = degenerate). */
int geometry_segment_triangle(const float start[3], const float end[3],
                              const float triangle[3][3], float *scalar,
                              float *fraction);
/* Recovered 0014D6E0: segment A->D against B,E,F with plane normal C.
   The argument order follows the EE registers: A, D, C, B, E, F.
   Returns 0 on hit, EE rejection classes 1, 2, 3, 5, 9 or 10, or -1
   for malformed input/non-finite host intermediates. Outputs are committed
   only on code 0. */
int geometry_vector_triangle(const float start[3], const float end[3],
                             const float normal[3], const float plane[3],
                             const float vertex1[3], const float vertex2[3],
                             float *scalar, float *plane_distance,
                             float *fraction);
/* Recovered 0014D8C0: optional second triangle B,F,G. A null vertex3
   preserves the first-triangle rejection. */
int geometry_vector_quad(const float start[3], const float end[3],
                         const float normal[3], const float plane[3],
                         const float vertex1[3], const float vertex2[3],
                         const float vertex3[3], float *scalar,
                         float *plane_distance, float *fraction);
/* Raw B/E/F vector probe returning the start distance. For indexed faces
   use geometry_indexed_face_vector, which selects the end distance. */
int geometry_triangle_test(void *state, const float start[3],
                           const float end[3], const float normal[3],
                           const float vertices[3][3], float *scalar,
                           float *fraction);
/* 001A2720 selector with the recovered 0014D6E0 triangle implementation. */
int geometry_indexed_face_vector(const UpdateBus *bus, uint32_t face,
                                 uint32_t vertices, uint32_t vertex_count,
                                 const float start[3], const float end[3],
                                 float limit, GeometryResult *out);
/* One selected, previously untested leaf entry. Allocation limits are
   supplied by the host; this does not maintain the multi-leaf visit set. */
int geometry_mesh_face(const UpdateBus *bus, uint32_t receiver, uint32_t index,
                       uint32_t face_count, uint32_t vertex_count,
                       const float start[3], const float end[3], float limit,
                       GeometryResult *out);

/* Internal checked mesh query. The caller supplies verified allocation bounds.
   The request budget pays for descent and every leaf entry (including repeats).
   Supply separate storage: hit output changes only on 1, optional statistics
   are published on 0 or 1. Errors may consume budget. */
typedef struct {
    uint32_t receiver, faces, vertices, budget;
    float start[3], end[3], limit, bias;
} MeshWalk;
typedef struct {
    GeometryResult hit;
    uint32_t index, leaves, tests, duplicates;
} MeshTrace;
int geometry_walk_mesh(const UpdateBus *bus, MeshWalk *request, MeshTrace *out,
                       uint32_t counts[3]); /* leaves, entries, acceptances */
/* Recorded 002ACA90 layout only. Validate dispatch and packed allocation
   spans before walking. Request, input vectors and outputs must be disjoint. */
int geometry_query_receiver(const UpdateBus *bus, uint32_t receiver,
                            const float start[3], const float end[3], float limit,
                            uint32_t *budget, MeshTrace *out, uint32_t counts[3]);

/* 002BF168 (manager table slot +0E4). The recovered loop keeps candidate
   enumeration, object-frame conversion, publication and final result
   separate. Unrecovered services are explicit host hooks. */
typedef struct { uint32_t list, index, object; } SceneCandidate;
/* Immutable host staging in append order (+30,+40,+50,+1C). Start a new
   zeroed cursor per query. Candidate.index is the position within the
   selected list, not the source index stored there. */
typedef struct { uint16_t count[4], indices[4][128]; } SceneLists;
typedef struct { uint32_t selector, position; } SceneCursor;
int scene_next_candidate(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                         const SceneLists *lists, SceneCursor *cursor, SceneCandidate *out);
typedef struct {
    int (*prepare)(void *state, uint32_t manager, const float start[3], const float end[3]);
    int (*enumerate)(void *state, uint32_t manager, uint32_t mask, uint32_t *budget,
                     SceneCandidate *candidate);
    int (*narrow)(void *state, uint32_t object, uint32_t receiver,
                  const float local_start[3], const float local_end[3],
                  float limit, GeometryResult *result);
    int (*publish)(void *state, uint32_t out, uint32_t object,
                   const GeometryResult *result);
    int (*notify)(void *state, uint32_t manager, uint32_t list, uint32_t index);
    int (*post)(void *state, uint32_t out, uint32_t published);
    int (*finish)(void *state, uint32_t manager);
} SceneQueryHooks;
int scene_query(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                 const float start[3], const float end[3], uint32_t out,
                 uint32_t *budget, const SceneQueryHooks *hooks);
/* Opt into the captured finite EE local-coordinate model. The synthetic
   runtime keeps its original host arithmetic through scene_query. */
int scene_local_segment(const float pose[12],const float start[3],const float end[3],
                        float local[6]);
int scene_query_guest_pose(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                           const float start[3], const float end[3], uint32_t out,
                           uint32_t *budget, const SceneQueryHooks *hooks);
int scene_publish(const UpdateBus *bus, uint32_t out, uint32_t object,
                  const GeometryResult *result);
/* Stage the full 00472A70 mesh copy on host storage. Source +26 and +29
   are supplied by the caller; destination +2A/+2B survive publication. */
int scene_pack_mesh(uint32_t output[11], uint32_t object, const GeometryResult *hit,
                    uint32_t index, uint16_t source26, uint8_t source29);
int scene_transform_result(uint32_t output[11], const float pose[12]);
/* Checked subset of 00292EA0. Unsupported paths return -1; only side
   hits write out. The caller supplies two centered capsule-local points. */
int geometry_capsule_side(const float xyz[6],float radius,float height,float limit,
                          GeometryResult *out);

typedef struct {
    float seconds;
    float reciprocal;
    uint32_t iterations;
} UpdateClock;

/* Explicit inputs to the 0025FA54 one-shot override, before clock clamping.
   The ordinary timing path remains host-supplied. */
typedef struct {
    uint32_t pending, busy;
    float nominal, rate, accumulated, scaled, published;
} ClockOverride;
/* -1 invalid, 0 ordinary path, 1 consumed. Only 1 changes state. */
int consume_clock_override(ClockOverride *clock, float scaled);

/* Final stage only. Input delta is already selected/scaled by the caller. */
int finish_clock(UpdateClock *clock, float minimum, float maximum);

#endif
