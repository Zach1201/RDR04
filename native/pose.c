#include "update.h"
#include <float.h>

static int pose_number(float value) {
    return value == value && value >= -FLT_MAX && value <= FLT_MAX;
}

/* 00144850: packed row-vector affine product. The caller at 0046D880
   aliases the left input, so defer all writes until the product is valid. */
int owner_pose_compose(const float left[12], const float right[12], float out[12]) {
    float result[12];
    if (!left || !right || !out) return 0;
    for (unsigned i=0;i<12;i++)
        if (!pose_number(left[i]) || !pose_number(right[i])) return 0;
    for (unsigned row=0;row<4;row++) {
        for (unsigned col=0;col<3;col++) {
            float value=left[3*row]*right[col];
            value+=left[3*row+1]*right[3+col];
            value+=left[3*row+2]*right[6+col];
            if (row==3) value+=right[9+col];
            if (!pose_number(value)) return 0;
            result[3*row+col]=value;
        }
    }
    for (unsigned i=0;i<12;i++) out[i]=result[i];
    return 1;
}

/*
 * 00147730 is a wrapper around 001477C8. The EE pose is four contiguous
 * XYZ groups: the first three groups are the basis and the fourth is the
 * translation. 001477C8 transposes the basis and computes -R^T*t.
 *
 * Use a temporary so the checked host boundary also supports the in-place
 * call made by the original wrapper. No output is committed for malformed
 * input or an arithmetic overflow.
 */
int owner_pose_inverse(const float input[12], float output[12]) {
    float result[12];
    if (!input || !output)
        return 0;
    for (unsigned i = 0; i < 12; ++i)
        if (!pose_number(input[i]))
            return 0;

    result[0] = input[0];
    result[1] = input[3];
    result[2] = input[6];
    result[3] = input[1];
    result[4] = input[4];
    result[5] = input[7];
    result[6] = input[2];
    result[7] = input[5];
    result[8] = input[8];

    result[9] = -(input[0] * input[9] +
                  input[1] * input[10] +
                  input[2] * input[11]);
    result[10] = -(input[3] * input[9] +
                   input[4] * input[10] +
                   input[5] * input[11]);
    result[11] = -(input[6] * input[9] +
                   input[7] * input[10] +
                   input[8] * input[11]);
    for (unsigned i = 0; i < 12; ++i)
        if (!pose_number(result[i]))
            return 0;
    for (unsigned i = 0; i < 12; ++i)
        output[i] = result[i];
    return 1;
}
