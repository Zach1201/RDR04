#include "../native/update.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int same(const float *actual, const float *expected) {
    return memcmp(actual, expected, 12 * sizeof(float)) == 0;
}

static int check_case(const float input[12], const float expected[12]) {
    float output[12];
    memset(output, 0xa5, sizeof output);
    return owner_pose_inverse(input, output) && same(output, expected);
}

int main(void) {
    static const float identity[12] = {
        1,0,0, 0,1,0, 0,0,1, 10,20,30
    };
    static const float identity_expected[12] = {
        1,0,0, 0,1,0, 0,0,1, -10,-20,-30
    };
    static const float general[12] = {
        1,2,3, 4,5,6, 7,8,9, 10,11,12
    };
    static const float general_expected[12] = {
        1,4,7, 2,5,8, 3,6,9, -68,-167,-266
    };
    float input[12], output[12], before[12];

    if (!check_case(identity, identity_expected) ||
        !check_case(general, general_expected))
        return 1;
    memcpy(input, general, sizeof input);
    if (!owner_pose_inverse(input, input) || !same(input, general_expected))
        return 2;

    memcpy(output, general_expected, sizeof output);
    memcpy(before, output, sizeof before);
    input[5] = NAN;
    if (owner_pose_inverse(input, output) || !same(output, before))
        return 3;
    memcpy(input, general, sizeof input);
    input[9] = INFINITY;
    if (owner_pose_inverse(input, output) || !same(output, before))
        return 4;
    if (owner_pose_inverse(NULL, output) || owner_pose_inverse(input, NULL))
        return 5;

    puts("PASS 00147730/001477C8 pose inverse: transpose, -R^T*t, alias and rejection cases");
    return 0;
}
