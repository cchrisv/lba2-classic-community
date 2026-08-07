/* Host tests for P2 camera-relative angle math (CAMREL.CPP pure helpers). */
#include "CAMREL.H"

#include <cstdio>
#include <cstdlib>

static int g_fails = 0;

#define EXPECT_EQ(a, b)                                                        \
    do {                                                                       \
        S32 _a = (S32)(a);                                                     \
        S32 _b = (S32)(b);                                                     \
        if (_a != _b) {                                                        \
            std::fprintf(stderr, "%s:%d: EXPECT_EQ(%s, %s) got %d want %d\n",   \
                         __FILE__, __LINE__, #a, #b, (int)_a, (int)_b);        \
            g_fails++;                                                         \
        }                                                                      \
    } while (0)

static void test_camera_forward(void) {
    /* Behind a hero facing 0: BetaCam = 2048. Screen-forward is 0. */
    EXPECT_EQ(CamRel_CameraForward(2048), 0);
    /* Hero facing 1024 → behind cam 1024; screen-forward 1024. */
    EXPECT_EQ(CamRel_CameraForward(1024), 1024);
    /* Wrap. */
    EXPECT_EQ(CamRel_CameraForward(0), 2048);
    EXPECT_EQ(CamRel_CameraForward(4096 + 2048), 0);
}

static void test_stick_offset_cardinals(void) {
    /* (90 - deg) * 4096/360, wrapped to 0..4095. */
    EXPECT_EQ(CamRel_StickDegreesToOffset(90.0f), 0);     /* screen-up */
    EXPECT_EQ(CamRel_StickDegreesToOffset(0.0f), 1024);   /* screen-right */
    EXPECT_EQ(CamRel_StickDegreesToOffset(180.0f), 3072); /* screen-left (−1024) */
    EXPECT_EQ(CamRel_StickDegreesToOffset(270.0f), 2048); /* screen-down */
    EXPECT_EQ(CamRel_StickDegreesToOffset(-270.0f), 0);   /* wrap to +90 */
}

static void test_target_chirality(void) {
    /* Camera looking along world 0 (BetaCam=2048). Stick up → face 0. */
    EXPECT_EQ(CamRel_TargetBeta(0, 90.0f), 0);
    /* Stick right → face +1024 from camera forward. */
    EXPECT_EQ(CamRel_TargetBeta(0, 0.0f), 1024);
    /* Stick left → face -1024 ≡ 3072. */
    EXPECT_EQ(CamRel_TargetBeta(0, 180.0f), 3072);
    /* Stick down → face away from camera. */
    EXPECT_EQ(CamRel_TargetBeta(0, 270.0f), 2048);

    /* Camera looking along 1024: stick up follows the camera. */
    EXPECT_EQ(CamRel_TargetBeta(1024, 90.0f), 1024);
    EXPECT_EQ(CamRel_TargetBeta(1024, 0.0f), 2048);
}

static void test_lerp_settles(void) {
    /* Already on target. */
    EXPECT_EQ(CamRel_LerpBeta(100, 100, 2, 3, 10), 100);
    /* Within threshold snaps. */
    EXPECT_EQ(CamRel_LerpBeta(100, 105, 2, 3, 10), 105);
    /* Large step halves (divisor 2). */
    EXPECT_EQ(CamRel_LerpBeta(0, 1000, 2, 3, 10), 500);
    /* Wrap across 0: from 4000 toward 100, shortest path is +196 → step. */
    {
        S32 next = CamRel_LerpBeta(4000, 100, 2, 3, 10);
        /* diff = 100 - 4000 = -3900 → +196 after wrap; /2 = 98. */
        EXPECT_EQ(next, (4000 + 98) & 4095);
    }
    /* Tiny residual still past threshold must not stall (min step). */
    EXPECT_EQ(CamRel_LerpBeta(0, 11, 36, 3, 10), 3);
}

int main(void) {
    test_camera_forward();
    test_stick_offset_cardinals();
    test_target_chirality();
    test_lerp_settles();

    if (g_fails) {
        std::fprintf(stderr, "camrel: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("camrel: ok\n");
    return 0;
}
