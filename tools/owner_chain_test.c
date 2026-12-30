#include "../native/update.h"

/* 0046D7F0..0046D880. Expose the caller's stack copy for comparison. */
#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_owner_chain(float *owner, const float *entry, float *scratch) {
    for (unsigned i = 0; i < 12; ++i)
        scratch[i] = entry[i];
    if (!owner_pose_inverse(scratch, scratch))
        return 0;
    return owner_pose_compose(owner, scratch, owner);
}
