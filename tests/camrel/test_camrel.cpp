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

static void test_view_forward_iso_vs_3d(void) {
    /* Iso screen-up is the fixed (-X,-Z) diagonal from LongProjectPointIso. */
    EXPECT_EQ(CamRel_ViewForward(2048, TRUE), CAMREL_ISO_SCREEN_UP);
    EXPECT_EQ(CamRel_ViewForward(0, TRUE), CAMREL_ISO_SCREEN_UP);
    EXPECT_EQ(CAMREL_ISO_SCREEN_UP, 2560);
    /* 3D still follows BetaCam. */
    EXPECT_EQ(CamRel_ViewForward(2048, FALSE), 0);
    EXPECT_EQ(CamRel_ViewForward(1024, FALSE), 1024);
    /* Iso W/A/D/S land on the screen axes via the same offset math. */
    EXPECT_EQ(CamRel_TargetBeta(CAMREL_ISO_SCREEN_UP, 90.0f), 2560);  /* W */
    EXPECT_EQ(CamRel_TargetBeta(CAMREL_ISO_SCREEN_UP, 180.0f), 3584); /* A */
    EXPECT_EQ(CamRel_TargetBeta(CAMREL_ISO_SCREEN_UP, 0.0f), 1536);   /* D */
    EXPECT_EQ(CamRel_TargetBeta(CAMREL_ISO_SCREEN_UP, 270.0f), 512);  /* S */
}

static void test_stick_offset_matches_tank_turn(void) {
    /* Engine ground truth (ManualRealAngle): I_LEFT → +Beta, I_RIGHT → −Beta.
       Digitiser: stick-left → I_LEFT, stick-right → I_RIGHT.
       Therefore stick-left offset must be +1024 and stick-right −1024. */
    EXPECT_EQ(CamRel_StickDegreesToOffset(90.0f), 0);     /* screen-up */
    EXPECT_EQ(CamRel_StickDegreesToOffset(180.0f), 1024); /* screen-left = I_LEFT */
    EXPECT_EQ(CamRel_StickDegreesToOffset(0.0f), 3072);   /* screen-right = I_RIGHT (−1024) */
    EXPECT_EQ(CamRel_StickDegreesToOffset(270.0f), 2048); /* screen-down */
    EXPECT_EQ(CamRel_StickDegreesToOffset(-270.0f), 0);   /* wrap to +90 */
}

static void test_target_chirality(void) {
    /* Camera looking along world 0 (BetaCam=2048). Stick up → face 0. */
    EXPECT_EQ(CamRel_TargetBeta(0, 90.0f), 0);
    /* Stick left → face +1024 (I_LEFT sense). */
    EXPECT_EQ(CamRel_TargetBeta(0, 180.0f), 1024);
    /* Stick right → face −1024 ≡ 3072 (I_RIGHT sense). */
    EXPECT_EQ(CamRel_TargetBeta(0, 0.0f), 3072);
    /* Stick down → face away from camera. */
    EXPECT_EQ(CamRel_TargetBeta(0, 270.0f), 2048);

    /* Camera looking along 1024: stick up follows the camera. */
    EXPECT_EQ(CamRel_TargetBeta(1024, 90.0f), 1024);
    EXPECT_EQ(CamRel_TargetBeta(1024, 180.0f), 2048);
}

static void test_keyboard_degrees(void) {
    /* Bits match INPUT.H: I_UP=1 I_DOWN=2 I_LEFT=4 I_RIGHT=8. */
    EXPECT_EQ(CamRel_KeyboardDegrees(0), -1);
    EXPECT_EQ(CamRel_KeyboardDegrees(1), 90);          /* up */
    EXPECT_EQ(CamRel_KeyboardDegrees(8), 0);           /* right */
    EXPECT_EQ(CamRel_KeyboardDegrees(2), 270);         /* down */
    EXPECT_EQ(CamRel_KeyboardDegrees(4), 180);         /* left */
    EXPECT_EQ(CamRel_KeyboardDegrees(1 | 8), 45);      /* up+right */
    EXPECT_EQ(CamRel_KeyboardDegrees(1 | 4), 135);     /* up+left */
    EXPECT_EQ(CamRel_KeyboardDegrees(2 | 4), 225);     /* down+left */
    EXPECT_EQ(CamRel_KeyboardDegrees(2 | 8), 315);     /* down+right */
    EXPECT_EQ(CamRel_KeyboardDegrees(1 | 2), -1);      /* up+down cancel */
    EXPECT_EQ(CamRel_KeyboardDegrees(4 | 8), -1);      /* left+right cancel */
}

static void test_lerp_settles(void) {
    EXPECT_EQ(CamRel_LerpBeta(100, 100, 2, 3, 10), 100);
    EXPECT_EQ(CamRel_LerpBeta(100, 105, 2, 3, 10), 105);
    EXPECT_EQ(CamRel_LerpBeta(0, 1000, 2, 3, 10), 500);
    {
        S32 next = CamRel_LerpBeta(4000, 100, 2, 3, 10);
        /* diff = 100 - 4000 = -3900 → +196 after wrap; /2 = 98. */
        EXPECT_EQ(next, (4000 + 98) & 4095);
    }
    EXPECT_EQ(CamRel_LerpBeta(0, 11, 36, 3, 10), 3);
}

int main(void) {
    test_camera_forward();
    test_view_forward_iso_vs_3d();
    test_stick_offset_matches_tank_turn();
    test_target_chirality();
    test_keyboard_degrees();
    test_lerp_settles();

    if (g_fails) {
        std::fprintf(stderr, "camrel: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("camrel: ok\n");
    return 0;
}
