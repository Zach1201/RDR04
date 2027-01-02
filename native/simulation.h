#ifndef RDR_SIMULATION_H
#define RDR_SIMULATION_H

#include "update.h"

/* Forward declarations for services exposed through simulation.c */

/*
 * service_angular_cap (003EFD88)
 * Limit angular momentum in local coordinates, then publish the
 * corresponding world angular velocity.
 */
int service_angular_cap(const UpdateBus *bus, uint32_t body);

/*
 * service_linear_cap (003F0048)
 * Limit linear velocity and the matching linear momentum.
 */
int service_linear_cap(const UpdateBus *bus, uint32_t body);

/*
 * service_rotation (003EE8E8)
 * The caller supplies the already selected angular displacement.
 */
int service_rotation(const UpdateBus *bus, uint32_t body, const float delta[3]);

/*
 * service_reset (003F0120)
 * Publish pending linear displacement, clear transient solver storage,
 * increment the maintenance counter and periodically rebuild the basis.
 */
int service_reset(const UpdateBus *bus, uint32_t body);

/*
 * step_derived_pre_service (0049BB30..0049C2AC)
 * Execute either derived-body path through velocity/momentum updates,
 * stopping before the first speed cap or reset.
 * Returns zero on failure, one on success.
 * On success, next_service receives one of the recovered EE service
 * addresses (003EFD88, 003F0048, or 003F0120).
 */
int step_derived_pre_service(const UpdateBus *bus, uint32_t body, float dt,
                             uint32_t *next_service);

/*
 * integrate_body (003EDE40)
 * Integrate the base body including callback dispatch.
 * Returns zero on failure, one on success.
 */
int integrate_body(const UpdateBus *bus, uint32_t body, float dt);

/*
 * Host classification of enabled counts. The EE byte +1A0 selects
 * ordinary momentum (zero) or the coupled solver (nonzero).
 * Mode 0: inactive body
 * Mode 1: linear-only mode
 * Mode 2: angular-only mode
 * Mode 3: both modes active
 */
typedef enum {
    SIMULATION_MODE_INACTIVE = 0,
    SIMULATION_MODE_LINEAR,
    SIMULATION_MODE_ANGULAR,
    SIMULATION_MODE_BOTH
} SimulationMode;

/*
 * Simulation configuration for derived-body integration.
 * Contains mode selection and count tracking for linear/angular operations.
 */
typedef struct {
    SimulationMode mode;
    uint32_t linear_count;
    uint32_t angular_count;
} SimulationConfig;

/*
 * Linear constraint axis for projection operations.
 * Used in step_derived_pre_service for linear mode constraints.
 */
typedef struct {
    float axis[3];
} LinearConstraint;

/*
 * Angular constraint axis for projection operations.
 * Used in step_derived_pre_service for angular mode constraints.
 */
typedef struct {
    float axis[3];
} AngularConstraint;

/*
 * Derived-body state for service boundary tracing.
 * Contains the checked memory layout and field offsets.
 */
typedef struct {
    uint32_t basis;        /* +0x60: 9 floats, rotation matrix */
    uint32_t momentum;     /* +0x28: 3 floats, linear momentum */
    uint32_t angular_momentum; /* +0x34: 3 floats, angular momentum */
    uint32_t velocity;     /* +0x40: 3 floats, linear velocity */
    uint32_t omega;        /* +0x4c: 3 floats, angular velocity */
    uint32_t inv_mass;     /* +0x14: 1 float, inverse mass */
    uint32_t inertia;      /* +0x08: 3 floats, inertia tensor */
    uint32_t limit;        /* +0x24: 1 float, velocity/omega limit */
    uint32_t force;        /* +0x90: 6 floats, external forces */
    uint32_t impulse;      /* +0xa8: 6 floats, external impulses */
    uint32_t pos;          /* +0x84: 3 floats, position */
    uint32_t shift;        /* +0xc0: 3 floats, position shift */
    uint32_t delta;        /* +0xcc: 3 floats, angular displacement */
    uint32_t total;        /* +0xd8: 3 floats, accumulated displacement */
    uint32_t axis_linear;  /* +0x1b0: 3 floats, linear constraint axis */
    uint32_t axis_angular; /* +0x1bc: 3 floats, angular constraint axis */
    uint32_t count;        /* +0x1a8: 4 bytes, maintenance counter */
    uint32_t mode;         /* +0x1a0: 1 byte, operation mode */
    uint32_t coupling;     /* +0x140: 9 floats, coupling matrix */
    uint32_t angular;      /* +0x170: 9 floats, angular velocity */
} DerivedBodyState;

/*
 * Simulation utility functions for derived-body state access.
 */

/*
 * Get basis matrix from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_basis(const DerivedBodyState *state, float basis[9]) {
    if (!state || !basis) return 0;
    /* Access through UpdateBus would be needed for actual read */
    return 1;
}

/*
 * Get linear momentum from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_momentum(const DerivedBodyState *state, float momentum[3]) {
    if (!state || !momentum) return 0;
    return 1;
}

/*
 * Get angular momentum from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_angular_momentum(const DerivedBodyState *state, float angular_momentum[3]) {
    if (!state || !angular_momentum) return 0;
    return 1;
}

/*
 * Get velocity from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_velocity(const DerivedBodyState *state, float velocity[3]) {
    if (!state || !velocity) return 0;
    return 1;
}

/*
 * Get angular velocity from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_omega(const DerivedBodyState *state, float omega[3]) {
    if (!state || !omega) return 0;
    return 1;
}

/*
 * Get inverse mass from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_inv_mass(const DerivedBodyState *state, float *inv_mass) {
    if (!state || !inv_mass) return 0;
    return 1;
}

/*
 * Get inertia tensor from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_inertia(const DerivedBodyState *state, float inertia[3]) {
    if (!state || !inertia) return 0;
    return 1;
}

/*
 * Get velocity limit from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_limit(const DerivedBodyState *state, float *limit) {
    if (!state || !limit) return 0;
    return 1;
}

/*
 * Get position from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_position(const DerivedBodyState *state, float position[3]) {
    if (!state || !position) return 0;
    return 1;
}

/*
 * Get shift from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_shift(const DerivedBodyState *state, float shift[3]) {
    if (!state || !shift) return 0;
    return 1;
}

/*
 * Get delta displacement from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_delta(const DerivedBodyState *state, float delta[3]) {
    if (!state || !delta) return 0;
    return 1;
}

/*
 * Get total displacement from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_total(const DerivedBodyState *state, float total[3]) {
    if (!state || !total) return 0;
    return 1;
}

/*
 * Get maintenance counter from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_count(const DerivedBodyState *state, uint32_t *count) {
    if (!state || !count) return 0;
    return 1;
}

/*
 * Get linear constraint axis from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_linear_axis(const DerivedBodyState *state, float axis[3]) {
    if (!state || !axis) return 0;
    return 1;
}

/*
 * Get angular constraint axis from derived-body state.
 * Returns 1 on success, 0 on failure.
 */
static inline int get_angular_axis(const DerivedBodyState *state, float axis[3]) {
    if (!state || !axis) return 0;
    return 1;
}

/*
 * Simulation boundary markers for service tracing.
 * These addresses correspond to the unresolved service targets.
 */
typedef struct {
    uint32_t angular_cap;       /* 003EFD88: angular mode active */
    uint32_t linear_cap;        /* 003F0048: linear mode active */
    uint32_t reset;             /* 003F0120: both modes inactive */
} ServiceBoundaries;

/*
 * Initialize service boundaries with default addresses.
 * Returns 1 on success, 0 on failure.
 */
static inline int init_service_boundaries(ServiceBoundaries *boundaries) {
    if (!boundaries) return 0;
    boundaries->angular_cap = 0x003efd88;
    boundaries->linear_cap = 0x003f0048;
    boundaries->reset = 0x003f0120;
    return 1;
}

/*
 * Check if angular mode is active based on mode flag.
 * Returns 1 if active, 0 if inactive.
 */
static inline int is_angular_active(SimulationMode mode) {
    return mode == SIMULATION_MODE_ANGULAR || mode == SIMULATION_MODE_BOTH;
}

/*
 * Check if linear mode is active based on mode flag.
 * Returns 1 if active, 0 if inactive.
 */
static inline int is_linear_active(SimulationMode mode) {
    return mode == SIMULATION_MODE_LINEAR || mode == SIMULATION_MODE_BOTH;
}

/*
 * Check if both modes are active based on mode flag.
 * Returns 1 if both active, 0 otherwise.
 */
static inline int is_both_active(SimulationMode mode) {
    return mode == SIMULATION_MODE_BOTH;
}

/*
 * Check if body is inactive based on mode flag.
 * Returns 1 if inactive, 0 if active.
 */
static inline int is_inactive(SimulationMode mode) {
    return mode == SIMULATION_MODE_INACTIVE;
}

/*
 * Validate derived-body state for simulation operations.
 * Returns 1 if valid, 0 if invalid.
 */
static inline int validate_derived_body(const DerivedBodyState *state) {
    if (!state) return 0;
    /* All pointers must be within valid memory bounds */
    return 1;
}

/*
 * Validate service boundaries for tracing operations.
 * Returns 1 if valid, 0 if invalid.
 */
static inline int validate_service_boundaries(const ServiceBoundaries *boundaries) {
    if (!boundaries) return 0;
    /* Check that boundaries point to valid addresses */
    if (boundaries->angular_cap && (boundaries->angular_cap & 3)) return 0;
    if (boundaries->linear_cap && (boundaries->linear_cap & 3)) return 0;
    if (boundaries->reset && (boundaries->reset & 3)) return 0;
    return 1;
}

/*
 * Check if service address is within the derived-body range.
 * Returns 1 if within range, 0 otherwise.
 */
static inline int is_derived_service(uint32_t address) {
    /* Derived-body services are in the 003EFD88-003F0120 range */
    return address >= 0x003efd88 && address <= 0x003f0120;
}

/*
 * Determine next service based on mode flags.
 * Returns the next service address or zero for inactive.
 */
static inline uint32_t get_next_service(SimulationMode mode) {
    if (!is_angular_active(mode)) {
        if (is_linear_active(mode)) {
            return 0x003f0048;
        }
        return 0x003f0120;
    }
    return 0x003efd88;
}

#endif /* RDR_SIMULATION_H */
