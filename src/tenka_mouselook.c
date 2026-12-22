/*
 * Codename Tenka (SCUS-94409) -- mouselook.
 *
 * Reverse-engineered facts this relies on (USA Rev 1):
 *   0x800565F4  u32  pointer to the player object (camera owner) in levels
 *   obj+0x26    u16  yaw, free-running counter, 4096 units = 360 deg,
 *                    increases when turning left
 *   obj+0xCC    s16  pitch, game clamps to [-768, 768], positive = look down
 *   0x80052104  u16  pause-menu flag (TENKA.BIN data), 0 while playing
 *   0x80018F70  u16  player-control-enabled flag (SCUS), 1 while playing
 *   0x8009FDF8       in-level per-frame update (TENKA.BIN); its first word
 *                    tells us the level engine overlay is resident
 *   0x800138D8 / 0x80013960  `bne v1, v0` after the game compares the pad
 *                    status/ID halfword with 0x4100 (digital pad). The game
 *                    rejects a DualShock (0x7300), but the runtime only grants
 *                    mouse capture to an analog P1, so we accept 0x7300 too.
 *                    The button bytes are at the same offsets in both reports.
 *
 * The mouse is read through the framework's local mouse policy (click in the
 * window to capture, Escape to release). Motion is accumulated host-side and
 * applied to the player's view angles once per guest VBlank.
 */
#include "mod_plugins.h"
#include "cpu_state.h"
#include "psx_keybinds.h"
#include <math.h>
#include <stdlib.h>

#define PLAYER_PTR      0x800565F4u
#define OBJ_YAW         0x26u
#define OBJ_PITCH       0xCCu
#define PAUSE_FLAG      0x80052104u
#define CONTROL_FLAG    0x80018F70u
#define LEVEL_UPDATE_FN 0x8009FDF8u
#define LEVEL_UPDATE_W0 0x27BDFF50u   /* addiu sp, sp, -0xB0 */
#define PITCH_LIMIT     768

#define PAD_CHECK_P1    0x800138D8u
#define PAD_CHECK_P1_W  0x14620019u   /* bne v1, v0, 0x80013940 */
#define PAD_CHECK_P2    0x80013960u
#define PAD_CHECK_P2_W  0x1462000Au   /* bne v1, v0, 0x8001398C */

/* Angle units per mouse count at sensitivity 1.00: 8192 counts per turn. */
#define BASE_SCALE      0.5

static double g_sens_x = BASE_SCALE, g_sens_y = BASE_SCALE;
static int g_invert_y = 0;
static double g_acc_x, g_acc_y;     /* pending mouse counts */
static double g_frac_yaw, g_frac_pitch;

static int tenka_in_gameplay(void) {
    uint32_t obj;
    if (psx_mod_read_word(LEVEL_UPDATE_FN) != LEVEL_UPDATE_W0) return 0;
    if (psx_mod_read_half(PAUSE_FLAG) != 0) return 0;
    if (psx_mod_read_half(CONTROL_FLAG) != 1) return 0;
    obj = psx_mod_read_word(PLAYER_PTR);
    return obj >= 0x80010000u && obj < 0x801FFF00u;
}

static void clear_motion(void) {
    g_acc_x = g_acc_y = 0.0;
    g_frac_yaw = g_frac_pitch = 0.0;
}

/* ---- mouse policy (main thread) ---- */
static int ml_eligible(uint32_t native_buttons) {
    (void)native_buttons;
    return tenka_in_gameplay();
}
static void ml_event(const PSXModMouseEvent* e) {
    if (e->type == PSX_MOD_MOUSE_MOTION) {
        g_acc_x += e->dx;
        g_acc_y += e->dy;
    } else if (e->type == PSX_MOD_MOUSE_RESET) {
        clear_motion();
    }
}
static void ml_sample(uint64_t now_ns, PSXModMouseOutput* out) {
    (void)now_ns;
    out->override_right = 0;   /* the game has no use for the right stick */
}

/* ---- guest-time application ---- */
static int take_whole(double* v) {
    double w = trunc(*v);
    *v -= w;
    return (int)w;
}
static void ml_vblank(void) {
    uint32_t obj;
    int dyaw, dpitch, pitch;
    if (!tenka_in_gameplay()) { clear_motion(); return; }
    if (g_acc_x == 0.0 && g_acc_y == 0.0) return;
    obj = psx_mod_read_word(PLAYER_PTR);

    g_frac_yaw -= g_acc_x * g_sens_x;              /* mouse right = turn right */
    g_frac_pitch += (g_invert_y ? -g_acc_y : g_acc_y) * g_sens_y;
    g_acc_x = g_acc_y = 0.0;

    dyaw = take_whole(&g_frac_yaw);
    if (dyaw)
        psx_mod_write_half(obj + OBJ_YAW,
                           (uint16_t)(psx_mod_read_half(obj + OBJ_YAW) + dyaw));

    dpitch = take_whole(&g_frac_pitch);
    if (dpitch) {
        pitch = (int16_t)psx_mod_read_half(obj + OBJ_PITCH) + dpitch;
        if (pitch > PITCH_LIMIT) { pitch = PITCH_LIMIT; g_frac_pitch = 0.0; }
        if (pitch < -PITCH_LIMIT) { pitch = -PITCH_LIMIT; g_frac_pitch = 0.0; }
        psx_mod_write_half(obj + OBJ_PITCH, (uint16_t)(int16_t)pitch);
    }
}

/* ---- DualShock acceptance ---- */
static void accept_dualshock(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (cpu->gpr[3] == 0x7300u) cpu->gpr[3] = 0x4100u;
}

static int option_int(const char* id, int fallback) {
    char buf[32];
    if (!psx_mod_current_option_value(id, buf, sizeof buf) || !buf[0]) return fallback;
    return atoi(buf);
}
static int option_bool(const char* id, int fallback) {
    char buf[16];
    if (!psx_mod_current_option_value(id, buf, sizeof buf) || !buf[0]) return fallback;
    return buf[0] == 't' || buf[0] == '1';
}

static void ml_activate(void) {
    static const PSXModMousePolicy policy = {
        sizeof(PSXModMousePolicy), PSX_MOD_MOUSE_HOLD_NONE,
        ml_eligible, ml_event, ml_sample
    };
    int sens = option_int("sensitivity", 100);
    int ratio = option_int("vertical_ratio", 100);
    g_sens_x = BASE_SCALE * sens / 100.0;
    g_sens_y = g_sens_x * ratio / 100.0;
    g_invert_y = option_bool("invert_y", 0);
    clear_motion();
    /* Mouse capture is only granted to an analog P1; the hooks below make
     * the game accept that report. */
    psx_mod_set_controller_mode_override(0, PSX_MOD_CONTROLLER_ANALOG);
    if (psx_mod_set_local_mouse_policy(&policy)) {
        psx_mod_set_local_mouse_persistent_capture(1);
        psx_mod_set_local_mouse_capture_across_transitions(1);
        /* Local framework patch: capture on entering gameplay, no click. */
        psx_mod_set_local_mouse_auto_capture(1);
    }
}

/* ---- WASD strafing ----
 * Tenka strafes with a modifier: Strafe/Lean (R2 in the DEFAULT config) held
 * turns Left/Right into sidesteps and leaves Up/Down as forward/back, so
 * diagonals work. The game never reads L3/R3, so they are free "virtual"
 * buttons: the keyboard binds A/D to L3/R3 and this transform delivers
 * L3 -> R2+Left, R3 -> R2+Right. Plain Left/Right (turning) stay available for
 * gamepads and anyone who binds them. Assumes the DEFAULT controller config. */
#define PAD_L3    0x0002u
#define PAD_R3    0x0004u
#define PAD_RIGHT 0x0020u
#define PAD_LEFT  0x0080u
#define PAD_R2    0x0200u

static int strafe_transform(const PSXModPadFrame* frame, PSXModPadOutput* out) {
    uint32_t b = out->buttons;               /* active-low */
    const int l3 = !(b & PAD_L3), r3 = !(b & PAD_R3);
    (void)frame;
    if (!l3 && !r3) return 0;
    b |= PAD_L3 | PAD_R3;
    b &= ~PAD_R2;
    if (l3) b &= ~PAD_LEFT;
    if (r3) b &= ~PAD_RIGHT;
    out->buttons = b;
    return 1;
}
/* Strafe speed. The game's strafe code (TENKA.BIN, in the in-level update)
 * picks a sideways push s2 = 300 for the first 10 game frames of a strafe,
 * then 150 (applied as trig*s2>>12 standing, >>13 crouched), independent of
 * frame time and of Run. Forward movement instead pushes trig*dt*K>>17 with
 * K = 340 running, 180 walking, 60 crouched. The burst makes A/D taps much
 * faster than W/S. Right after s2 is chosen we replace it with the forward
 * push for the current state, so strafing matches forward speed and has no
 * burst. */
#define STRAFE_SITE      0x800A01D8u   /* lui v1, 0x8006 (s2 already chosen) */
#define STRAFE_SITE_W    0x3C038006u
#define DT_ADDR          0x80064130u   /* frame time, ms (33 at 30 fps) */
#define STANDING_FLAG    0x800595B4u   /* 1 standing, 0 crouched */
#define RUN_MASK_ADDR    0x80052112u   /* action bit of Run */
#define RUN_ALLOWED      0x8003B66Au   /* forward code only runs when == 1 */

static void strafe_speed(struct CPUState* cpu, uint32_t address) {
    int dt = (int16_t)psx_mod_read_half(DT_ADDR);
    uint32_t held = cpu->gpr[4] & 0xFFFFu;   /* a0 = held actions here */
    int s2;
    (void)address;
    if (psx_mod_read_half(STANDING_FLAG) == 1) {
        int run = (held & psx_mod_read_half(RUN_MASK_ADDR)) &&
                  psx_mod_read_half(RUN_ALLOWED) == 1;
        s2 = (dt * (run ? 340 : 180)) >> 5;   /* applied >>12 */
    } else {
        s2 = (dt * 60) >> 4;                  /* applied >>13 */
    }
    cpu->gpr[18] = (uint32_t)s2;              /* s2 */
}

static void strafe_activate(void) {
    static const PSXModPadTransform t = {
        sizeof(PSXModPadTransform),
        PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_DIGITAL) | PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_DUALSHOCK),
        PSX_MOD_PAD_DUALSHOCK,
        strafe_transform
    };
    psx_mod_set_pad_transform(0, &t);
}
PSX_MOD_CONSTRUCTOR(register_tenka_strafe) {
    (void)psx_mod_register_activation_plugin("tenka.strafekeys", strafe_activate);
    (void)psx_mod_register_instruction_plugin("tenka.strafespeed", STRAFE_SITE,
                                              STRAFE_SITE_W, strafe_speed);
}

/* Optional diagonal normalisation. Between 0x800A0188 (before the strafe
 * code) and 0x800A09C8 (after the backward code) only the movement pushes
 * change the player's x/z velocity. When forward/back and a strafe are both
 * active, the summed push is scaled by 1/sqrt(2), so diagonals are no faster
 * than straight movement. Off by default: the classic feel is kept. */
#define MOVE_BEGIN       0x800A0188u
#define MOVE_BEGIN_W     0x96840000u   /* lhu a0, 0(s4) */
#define MOVE_END         0x800A09C8u
#define MOVE_END_W       0x96820000u   /* lhu v0, 0(s4) */
#define MASK_FORWARD     0x800653BCu
#define MASK_BACK        0x800653BEu
#define MASK_STRAFE_R    0x800653C4u
#define MASK_STRAFE_L    0x800653C6u
#define MASK_STRAFE_MOD  0x8005E0E2u
#define OBJ_VX           0xD0u
#define OBJ_VZ           0xD4u

static int g_diag_armed;
static int16_t g_diag_vx, g_diag_vz;

static void diag_begin(struct CPUState* cpu, uint32_t address) {
    const uint32_t obj = cpu->gpr[17];          /* s1 = player object */
    (void)address;
    g_diag_vx = (int16_t)psx_mod_read_half(obj + OBJ_VX);
    g_diag_vz = (int16_t)psx_mod_read_half(obj + OBJ_VZ);
    g_diag_armed = 1;
}
static void diag_end(struct CPUState* cpu, uint32_t address) {
    const uint32_t obj = cpu->gpr[17];
    const uint16_t held = psx_mod_read_half(cpu->gpr[20]);   /* s4 = pad struct */
    int axial, strafe, dx, dz;
    (void)address;
    if (!g_diag_armed) return;
    g_diag_armed = 0;
    axial = (held & (psx_mod_read_half(MASK_FORWARD) | psx_mod_read_half(MASK_BACK))) != 0;
    strafe = (held & psx_mod_read_half(MASK_STRAFE_MOD)) &&
             (held & (psx_mod_read_half(MASK_STRAFE_R) | psx_mod_read_half(MASK_STRAFE_L)));
    if (!axial || !strafe) return;
    dx = (int16_t)psx_mod_read_half(obj + OBJ_VX) - g_diag_vx;
    dz = (int16_t)psx_mod_read_half(obj + OBJ_VZ) - g_diag_vz;
    psx_mod_write_half(obj + OBJ_VX, (uint16_t)(int16_t)(g_diag_vx + dx * 181 / 256));
    psx_mod_write_half(obj + OBJ_VZ, (uint16_t)(int16_t)(g_diag_vz + dz * 181 / 256));
}
PSX_MOD_CONSTRUCTOR(register_tenka_diagonal) {
    (void)psx_mod_register_instruction_plugin("tenka.diagonal.begin", MOVE_BEGIN,
                                              MOVE_BEGIN_W, diag_begin);
    (void)psx_mod_register_instruction_plugin("tenka.diagonal.end", MOVE_END,
                                              MOVE_END_W, diag_end);
}

/* ---- FMV skipping ----
 * Every overlay (LEGAL, ANIM = movie player, FRONT = front end, TENKA) loads
 * at 0x80036888. "Intro" mode turns on the runtime's FMV auto-skip (which
 * holds START while an MDEC+XA movie streams; Tenka's player aborts on START)
 * from power-on until the front end first becomes resident, so the Psygnosis
 * logo and INTRO.STR are skipped but story cutscenes still play. */
#define OVERLAY_BASE    0x80036888u
#define FRONT_W0        0x80038230u
#define FRONT_W1        0x80038188u

static int g_skip_mode;      /* 0 off, 1 intro only, 2 all */
static int g_intro_done;

static void skip_activate(void) {
    char buf[16] = "";
    psx_mod_current_option_value("mode", buf, sizeof buf);
    g_skip_mode = buf[0] == 'a' ? 2 : buf[0] == 'o' ? 0 : 1;
    g_intro_done = 0;
    if (g_skip_mode) psx_mod_set_auto_skip_fmv(1);
}
static void skip_vblank(void) {
    if (g_skip_mode != 1 || g_intro_done) return;
    if (psx_mod_read_word(OVERLAY_BASE) == FRONT_W0 &&
        psx_mod_read_word(OVERLAY_BASE + 4) == FRONT_W1) {
        g_intro_done = 1;
        psx_mod_set_auto_skip_fmv(0);
    }
}

PSX_MOD_CONSTRUCTOR(register_tenka_skip_fmv) {
    (void)psx_mod_register_activation_plugin("tenka.skipfmv", skip_activate);
    (void)psx_mod_register_vblank_plugin("tenka.skipfmv.watch", skip_vblank);
}

PSX_MOD_CONSTRUCTOR(register_tenka_mouselook) {
    (void)psx_mod_register_activation_plugin("tenka.mouselook", ml_activate);
    (void)psx_mod_register_vblank_plugin("tenka.mouselook.view", ml_vblank);
    (void)psx_mod_register_instruction_plugin("tenka.dualshock.p1", PAD_CHECK_P1,
                                              PAD_CHECK_P1_W, accept_dualshock);
    (void)psx_mod_register_instruction_plugin("tenka.dualshock.p2", PAD_CHECK_P2,
                                              PAD_CHECK_P2_W, accept_dualshock);
}

/* ---- Precise near geometry (PGXP) ----
 * Near the camera the level renderer subdivides large polygons: 0x800C13E0
 * averages two camera-space vertices (scratchpad 0x1F800180, 16-byte slots of
 * int32 x/y/z) and 0x800C1518 projects the midpoint on the CPU instead of with
 * RTPS:  sx = x*H/z (x*H>>3 when z < 9), clamped to +/-250, plus the screen
 * centre (half of 0x800595C6/0x80059CE6, plus 0x80066322/0x80066324). The
 * integer divide drops the sub-pixel part and no depth reaches the GTE, so
 * PGXP drew those vertices snapped and affine next to precise RTPS corners:
 * kinked edges, cracks and swimming textures on nearby walls and floors.
 * H here equals the GTE's H and z equals RTPS SZ, so this replacement does the
 * guest's exact integer work (same results in every register it writes) and
 * publishes the exact point with z as its depth on $v0. */
#define PROJ_FN     0x800C1518u
#define PROJ_W0     0x3C088005u   /* lui  t0, 0x8005        */
#define PROJ_W1     0x85081878u   /* lh   t0, 0x1878(t0)    */
#define PROJ_WLAST  0x012A1025u   /* or   v0, t1, t2 (0x800C1614, delay slot) */

extern void pgxp_native_clobber(struct CPUState* cpu, uint32_t gpr_mask, uint32_t gte_mask);

static int32_t proj_clamp(int32_t v, int32_t* t6, int32_t* t7, int* clamped) {
    if (!(v < 250)) { *t6 = 0; *t7 = 250; *clamped = 1; return 250; }
    *t7 = -250;
    *t6 = v < -250;
    if (*t6) { *clamped = 1; return -250; }
    return v;
}

static int precise_projection(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (psx_mod_read_word(PROJ_FN) != PROJ_W0 || psx_mod_read_word(PROJ_FN + 4) != PROJ_W1 ||
        psx_mod_read_word(PROJ_FN + 0xFC) != PROJ_WLAST) return 0;
    const uint32_t a0 = cpu->gpr[4];
    const int32_t H = (int16_t)psx_mod_read_half(0x80051878u);
    const int32_t x = (int32_t)psx_mod_read_word(a0);
    const int32_t y = (int32_t)psx_mod_read_word(a0 + 4);
    const int32_t z = (int32_t)psx_mod_read_word(a0 + 8);
    const int64_t px = (int64_t)x * H, py = (int64_t)y * H;
    int32_t t1 = (int32_t)(uint32_t)px, t2 = (int32_t)(uint32_t)py;
    int32_t t6 = z < 9, t7;
    if (t6) {
        t1 >>= 3; t2 >>= 3;
        cpu->hi = (uint32_t)((uint64_t)py >> 32); cpu->lo = (uint32_t)py;
    } else {
        cpu->lo = (uint32_t)(t2 / z); cpu->hi = (uint32_t)(t2 % z);
        t1 /= z; t2 /= z;
    }
    int clamped = 0;
    t1 = proj_clamp(t1, &t6, &t7, &clamped);
    t2 = proj_clamp(t2, &t6, &t7, &clamped);
    const int32_t cx = ((int32_t)(int16_t)psx_mod_read_half(0x800595C6u) >> 1)
                     + (int16_t)psx_mod_read_half(0x80066322u);
    const int32_t t0 = (int32_t)(int16_t)psx_mod_read_half(0x80059CE6u) >> 1;
    const int32_t t9 = (int16_t)psx_mod_read_half(0x80066324u);
    const int32_t cy = t0 + t9;
    t1 += cx; t2 += cy;
    const uint32_t r1 = (uint32_t)t1 & 0xFFFFu, r2 = ((uint32_t)t2 & 0xFFFFu) << 16;
    cpu->gpr[8] = (uint32_t)t0;  cpu->gpr[9] = r1;  cpu->gpr[10] = r2;
    cpu->gpr[11] = (uint32_t)x;  cpu->gpr[12] = (uint32_t)y;  cpu->gpr[13] = (uint32_t)z;
    cpu->gpr[14] = (uint32_t)t6; cpu->gpr[15] = (uint32_t)t7; cpu->gpr[25] = (uint32_t)t9;
    cpu->gpr[2] = r1 | r2;
    pgxp_native_clobber(cpu, (0xFFu << 8) | (1u << 25) | (1u << 2), 0);
    /* Exact point only for a real divide whose 32-bit products did not wrap.
     * A point the +/-250 clamp pinned (floor just ahead of the camera, worst
     * when crouching) keeps its UVs at the pinned corner, so the texture
     * stretched along the screen's bottom edge; publish its true position
     * (off-screen, clipped by the GPU) with depth instead. */
    if (clamped) {
        psx_mod_counter_add("proj.clamped", 1);
        if (t6 || z < 9) psx_mod_counter_add("proj.clamped.near_z", 1);
        else if (px != (int32_t)px || py != (int32_t)py) psx_mod_counter_add("proj.clamped.ovf", 1);
    }
    if (!t6 && z >= 9 && px == (int32_t)px && py == (int32_t)py) {
        const double ex = (double)px / z + cx, ey = (double)py / z + cy;
        if (!clamped)
            (void)psx_mod_pgxp_publish_gpr_vertex(cpu, 2, ex, ey, (double)z);
        else if (psx_mod_pgxp_publish_gpr_vertex_unclamped(cpu, 2, ex, ey, (double)z))
            psx_mod_counter_add("proj.clamped.published", 1);
        else
            psx_mod_counter_add(ey >= 4096.0 || ey <= -4096.0 || ex >= 4096.0 || ex <= -4096.0
                                ? "proj.clamped.range" : "proj.clamped.refused", 1);
    }
    /* Homogeneous point for every projection, also at or behind the camera
     * (signed z): screen = (X/Z, Y/Z). The screen-row clipper below cuts edges
     * with it in 3D, where an end the projection could only clamp still has a
     * true position. near_z as the GTE's (H/2). */
    if (!psx_mod_pgxp_projection_tracking()) {
        psx_mod_pgxp_set_projection_tracking(1);
        psx_mod_counter_add("proj.tracking_armed", 1);
    }
    (void)psx_mod_pgxp_publish_gpr_projection(cpu, 2, (double)px + (double)cx * z,
                                              (double)py + (double)cy * z, (double)z,
                                              H > 0 ? H / 2.0 : 1.0);
    return 1;
}

/* ---- Screen-space clip vertices (PGXP) ----
 * The world triangle emitter 0x8008392C cuts a triangle that crosses screen
 * row 320 (the floor just ahead of the camera; most of it when crouching) in
 * SCREEN space. For each cut edge it blends the two end vertices' RGB and UV
 * bytes (0x80029A30, twice) and their XY, copied as halfwords to sp+0x60 /
 * sp+0x68 (0x800298C0), all with the same weights (a2 = the a0 end's, a3 =
 * the a1 end's, a2 + a3 = 0x1000). The copies carry no precise data and the
 * UV is blended linearly in screen space, so every cut triangle drew affine
 * and its texture swam along the bottom of the screen.
 *
 * At the XY blend's store (0x80029938) the cut vertex gets the point where
 * the end vertices' PRECISE edge crosses the game's cut row and the
 * perspective-correct (harmonic) depth there, and the u, v bytes the game
 * just stored for that cut are replaced by the perspective-correct UV. The
 * cut stays on the game's row, below the view, so nothing it dropped shows.
 * The clipper assembles its triangles through more halfword/unaligned
 * copies, so the vertex is noted by its packed XY word and UV and attached to
 * the finished triangle at AddPrim (0x8002265C called from the clipper).
 * Only the clipper's scratch UV entries change, and only when both ends have
 * precise data (not for ends at or behind the camera). */
#define CLIP_STORE_XY   0x80029938u
#define CLIP_STORE_W    0xADA80000u   /* sw t0, 0(t5) */
#define CLIP_RA_SITE1   0x80083EF4u   /* jal 0x800298C0 at 0x80083EEC */
#define CLIP_RA_SITE2   0x8008422Cu   /* jal 0x800298C0 at 0x80084224 */
#define UVBLEND_FN      0x80029A30u   /* 3-byte blend used for RGB and UV */
#define UVBLEND_W0      0x90880000u   /* lbu t0, 0(a0) */
/* UV blends: the second 0x80029A30 call of each cut (the first is RGB); two
 * paths per XY site, ends swapped between them */
#define UV_RA_SITE1A    0x80083DA4u   /* jal 0x80029A30 at 0x80083D9C */
#define UV_RA_SITE1B    0x80083EB4u   /* jal 0x80029A30 at 0x80083EAC */
#define UV_RA_SITE2A    0x800840D0u   /* jal 0x80029A30 at 0x800840C8 */
#define UV_RA_SITE2B    0x800841ECu   /* jal 0x80029A30 at 0x800841E4 */
#define ADDPRIM_FN      0x8002265Cu
#define ADDPRIM_W0      0x3C0600FFu   /* lui a2, 0x00FF */
#define ADDPRIM_RA_CLIP 0x80084704u   /* jal AddPrim at 0x800846FC */

/* A vertex is told apart by its packed XY word AND its UV: two cut vertices
 * can share an integer XY (an edge end the projection clamped) yet lie far
 * apart once precise, and each has its own UV. */
typedef struct { uint32_t word, uv, seq; double x, y, z; } ClipNote;
static ClipNote g_clip_notes[16];
static uint32_t g_clip_seq;

/* The UV blend for a cut edge (same weights, called just before its XY
 * blend). Bytes 0/1 = u/v. */
static struct { uint32_t ra, a0, a1, out, k0, k1, live; } g_uv_call;

static void clip_uv_call(struct CPUState* cpu, uint32_t address) {
    (void)address;
    const uint32_t ra = cpu->gpr[31];
    if (ra != UV_RA_SITE1A && ra != UV_RA_SITE1B && ra != UV_RA_SITE2A && ra != UV_RA_SITE2B) return;
    g_uv_call.ra = ra; g_uv_call.a0 = cpu->gpr[4]; g_uv_call.a1 = cpu->gpr[5];
    g_uv_call.k0 = cpu->gpr[6]; g_uv_call.k1 = cpu->gpr[7];
    g_uv_call.out = psx_mod_read_word(cpu->gpr[29] + 0x10u);
    g_uv_call.live = 1;
}

static void clip_note(uint32_t word, uint32_t uv, double x, double y, double z) {
    ClipNote* n = &g_clip_notes[g_clip_seq & 15u];
    n->word = word; n->uv = uv & 0xFFFFu; n->seq = ++g_clip_seq; n->x = x; n->y = y; n->z = z;
}

/* The prim vertex a blend input was copied from (the clipper's candidate
 * pointer holding the same word), as a homogeneous point h = (X, Y, Z) with
 * screen = (X/Z, Y/Z): its projection when it carries one (also at or behind
 * the camera), else its precise vertex. */
static int clip_source(struct CPUState* cpu, uint32_t word, double h[3]) {
    const uint32_t sp = cpu->gpr[29];
    const uint32_t cand[5] = { cpu->gpr[20], cpu->gpr[22], cpu->gpr[18] + 8u,
                               psx_mod_read_word(sp + 0xB0u) + 8u,
                               psx_mod_read_word(sp + 0xC0u) - 2u };
    for (int i = 0; i < 5; ++i) {
        const uint32_t a = cand[i];
        if ((a & 3u) || (a & 0x1FFFFFFFu) >= 0x200000u || psx_mod_read_word(a) != word) continue;
        if (psx_mod_pgxp_read_word_projection(a, &h[0], &h[1], &h[2])) return 1;
        double x, y, z;
        if (psx_mod_pgxp_read_word_vertex(a, &x, &y, &z)) {
            h[0] = x * z; h[1] = y * z; h[2] = z;
            psx_mod_counter_add("clip.src_vertex_only", 1);
            return 1;
        }
    }
    return 0;
}

static void clip_vertex_note(struct CPUState* cpu, uint32_t address) {
    (void)address;
    const uint32_t ra = cpu->gpr[31];
    if (ra != CLIP_RA_SITE1 && ra != CLIP_RA_SITE2) return;
    /* Its UV blend: the call just before, same weights (a0 = the same end). */
    const int uv_site = ra == CLIP_RA_SITE1
        ? (g_uv_call.ra == UV_RA_SITE1A || g_uv_call.ra == UV_RA_SITE1B)
        : (g_uv_call.ra == UV_RA_SITE2A || g_uv_call.ra == UV_RA_SITE2B);
    const int uv_ok = g_uv_call.live && uv_site &&
                      g_uv_call.k0 == cpu->gpr[6] && g_uv_call.k1 == cpu->gpr[7];
    g_uv_call.live = 0;
    if (!uv_ok) { psx_mod_counter_add("clip.no_uv", 1); return; }
    const uint32_t a0 = cpu->gpr[4], a1 = cpu->gpr[5];
    const uint32_t w0 = psx_mod_read_word(a0), w1 = psx_mod_read_word(a1);
    double h0[3], h1[3];
    if (!clip_source(cpu, w0, h0) || !clip_source(cpu, w1, h1)) {
        psx_mod_counter_add("clip.src_imprecise", 1); return; }
    /* Cut the 3D edge where it projects onto the game's row (the part past
     * the row was dropped, so the cut stays on it): Y(t) = row * Z(t), with
     * h(t) = h0 + t (h1 - h0) linear in camera space. */
    const double row = (double)(int16_t)(cpu->gpr[8] >> 16);
    const double den = (h1[1] - h0[1]) - row * (h1[2] - h0[2]);
    if (den == 0.0) return;
    double t = (row * h0[2] - h0[1]) / den;
    if (!(t >= -1e-6 && t <= 1.0 + 1e-6)) { psx_mod_counter_add("clip.no_cross", 1); return; }
    t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
    const double z = h0[2] + t * (h1[2] - h0[2]);
    if (!(z >= 1.0)) { psx_mod_counter_add("clip.behind", 1); return; }
    const double x = (h0[0] + t * (h1[0] - h0[0])) / z;
    /* UV is linear along the 3D edge. */
    const uint32_t uv0 = psx_mod_read_word(g_uv_call.a0) & 0xFFFFu;
    const uint32_t uv1 = psx_mod_read_word(g_uv_call.a1) & 0xFFFFu;
    long u = lround((double)(uv0 & 0xFFu) + t * ((double)(uv1 & 0xFFu) - (double)(uv0 & 0xFFu)));
    long v = lround((double)(uv0 >> 8) + t * ((double)(uv1 >> 8) - (double)(uv0 >> 8)));
    u = u < 0 ? 0 : u > 255 ? 255 : u;
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    psx_mod_write_byte(g_uv_call.out, (uint8_t)u);
    psx_mod_write_byte(g_uv_call.out + 1u, (uint8_t)v);
    if (h0[2] >= 1.0) clip_note(w0, uv0, h0[0] / h0[2], h0[1] / h0[2], h0[2]);
    if (h1[2] >= 1.0) clip_note(w1, uv1, h1[0] / h1[2], h1[1] / h1[2], h1[2]);
    clip_note(cpu->gpr[8], ((uint32_t)v << 8) | (uint32_t)u, x, row, z);
    psx_mod_counter_add("clip.noted", 1);
}

static void clip_prim_attach(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (cpu->gpr[31] != ADDPRIM_RA_CLIP) return;
    const uint32_t prim = cpu->gpr[5];
    const uint8_t code = (uint8_t)(psx_mod_read_word(prim + 4u) >> 24);
    if ((code & 0xFCu) != 0x34u) return;              /* POLY_GT3 only */
    static const uint32_t XY_OFF[3] = {0x08u, 0x14u, 0x20u};
    for (int v = 0; v < 3; ++v) {
        const uint32_t addr = prim + XY_OFF[v];
        double x, y, z;
        if (psx_mod_pgxp_read_word_vertex(addr, &x, &y, &z)) continue;
        const uint32_t word = psx_mod_read_word(addr);
        const uint32_t uv = psx_mod_read_word(addr + 4u) & 0xFFFFu;
        const ClipNote* best = NULL;
        for (int i = 0; i < 16; ++i) {
            const ClipNote* n = &g_clip_notes[i];
            if (n->seq && n->word == word && n->uv == uv && g_clip_seq - n->seq < 12u &&
                (!best || n->seq > best->seq)) best = n;
        }
        if (!best) { psx_mod_counter_add("clip.attach_miss", 1); continue; }
        if (psx_mod_pgxp_publish_word_vertex(addr, best->x, best->y, best->z, 1))
            psx_mod_counter_add("clip.attached", 1);
        else
            psx_mod_counter_add("clip.attach_refused", 1);
    }
}

static void precise_activate(void) {
    (void)psx_mod_set_function_replacement(PROJ_FN, precise_projection);
}

PSX_MOD_CONSTRUCTOR(register_tenka_precise_geometry) {
    (void)psx_mod_register_activation_plugin("tenka.precisegeometry", precise_activate);
    (void)psx_mod_register_instruction_plugin("tenka.precisegeometry.clip", UVBLEND_FN,
                                              UVBLEND_W0, clip_uv_call);
    (void)psx_mod_register_instruction_plugin("tenka.precisegeometry.clip", CLIP_STORE_XY,
                                              CLIP_STORE_W, clip_vertex_note);
    (void)psx_mod_register_instruction_plugin("tenka.precisegeometry.clip", ADDPRIM_FN,
                                              ADDPRIM_W0, clip_prim_attach);
}

/* ---- Widescreen ----
 * Native-wide rendering: the framework widens the view and the GPU surface;
 * the game's own screen-edge culls are widened in game.toml [widescreen.cull].
 * The game's WIDESCREEN menu option (0x80019DBC) is a 160-line letterbox, not
 * an anamorphic mode, and is unrelated. */
/* World frames: the level engine is resident and a player object exists.
 * Looser than tenka_in_gameplay() so the pause menu, drawn over the 3D view,
 * stays wide. FMVs keep the framework's own 4:3 rule. */
static int widescreen_world_scene(void) {
    uint32_t obj;
    if (psx_mod_read_word(LEVEL_UPDATE_FN) != LEVEL_UPDATE_W0) return 0;
    obj = psx_mod_read_word(PLAYER_PTR);
    return obj >= 0x80010000u && obj < 0x801FFF00u;
}

static void widescreen_activate(void) {
    char buf[16] = "";
    psx_mod_set_world_scene_predicate(widescreen_world_scene);
    /* Near-camera corners (behind the camera, or clamped by the title's CPU
     * projection) fold the triangles that only the wider view reveals: walls
     * lost wedges at the screen edges when hugged. The GPU clips such
     * triangles in homogeneous space from their PGXP projections (GTE ones,
     * and the CPU ones precise_projection publishes). Inactive at 4:3. */
    psx_mod_set_native_wide_projection_correction(1);
    psx_mod_current_option_value("aspect", buf, sizeof buf);
    if (buf[0] == '2') {
        (void)psx_mod_set_fixed_display_aspect(21u, 9u);
    } else if (buf[0] == 'f') {
        (void)psx_mod_set_fixed_display_aspect(16u, 9u);
        (void)psx_mod_set_adaptive_display_aspect(0u, 0u);
    } else {
        (void)psx_mod_set_fixed_display_aspect(16u, 9u);
    }
}

/* Object/room bounding-box visibility test at 0x8007B3F4 (called from the
 * frame renderer 0x80078CF4): it projects 8 box corners and keeps the box when
 * some corner X > 0 (bgtz chain, last test blez) and some corner X < width
 * (width loaded at 0x8007B780, widened by game.toml clip_edge_x_load_sites).
 * Before each left-edge branch add the live widescreen margin to the tested X,
 * so the test reads X > -margin. Identity at 4:3 (margin 0). */
static const uint32_t BBOX_LEFT_SITES[8][2] = {
    {0x8007B6DCu, 0x1C400023u}, {0x8007B6ECu, 0x1C40001Fu},
    {0x8007B6FCu, 0x1C40001Bu}, {0x8007B70Cu, 0x1C400017u},
    {0x8007B71Cu, 0x1C400013u}, {0x8007B734u, 0x1C40000Du},
    {0x8007B74Cu, 0x1C400007u}, {0x8007B764u, 0x18400002u},
};
static void bbox_left_widen(struct CPUState* cpu, uint32_t address) {
    (void)address;
    const int32_t m = psx_mod_widescreen_x_margin();
    if (m > 0) cpu->gpr[2] = (uint32_t)((int32_t)cpu->gpr[2] + m);
}

/* Second 8-corner box test inside 0x800C0004 (object visibility, called from
 * 0x800BFE44). Corner X values sit at +0x40..+0x5C of the scratch block and are
 * tested with `bgtz tN, keep` across t0..t3, so each site names its register.
 * The paired right-edge `slti tN, tM, 0x100` tests are game.toml slti_sites. */
static const uint32_t OBJBOX_LEFT_SITES[8][3] = {
    {0x800C1254u, 0x1D200011u,  9u}, {0x800C125Cu, 0x1D00000Fu,  8u},
    {0x800C1264u, 0x1D60000Du, 11u}, {0x800C126Cu, 0x1D40000Bu, 10u},
    {0x800C1274u, 0x1D200009u,  9u}, {0x800C127Cu, 0x1D000007u,  8u},
    {0x800C1284u, 0x1D600005u, 11u}, {0x800C128Cu, 0x1D400003u, 10u},
};
static void objbox_left_widen(struct CPUState* cpu, uint32_t address) {
    const int32_t m = psx_mod_widescreen_x_margin();
    if (m <= 0) return;
    for (int i = 0; i < 8; ++i)
        if (OBJBOX_LEFT_SITES[i][0] == address) {
            const uint32_t r = OBJBOX_LEFT_SITES[i][2];
            cpu->gpr[r] = (uint32_t)((int32_t)cpu->gpr[r] + m);
            return;
        }
}

PSX_MOD_CONSTRUCTOR(register_tenka_widescreen) {
    static const char* ids[8] = {
        "tenka.widescreen.bbox0", "tenka.widescreen.bbox1", "tenka.widescreen.bbox2",
        "tenka.widescreen.bbox3", "tenka.widescreen.bbox4", "tenka.widescreen.bbox5",
        "tenka.widescreen.bbox6", "tenka.widescreen.bbox7"};
    (void)psx_mod_register_activation_plugin("tenka.widescreen", widescreen_activate);
    for (int i = 0; i < 8; ++i)
        (void)psx_mod_register_instruction_plugin(ids[i], BBOX_LEFT_SITES[i][0],
                                                  BBOX_LEFT_SITES[i][1], bbox_left_widen);
    for (int i = 0; i < 8; ++i)
        (void)psx_mod_register_instruction_plugin("tenka.widescreen.objbox",
                                                  OBJBOX_LEFT_SITES[i][0],
                                                  OBJBOX_LEFT_SITES[i][1], objbox_left_widen);
}

/* ------------------------------------------------------------------ */
/* 60 fps (experimental). The engine is variable-timestep: each frame it
 * reads root counter 1 (HBlanks since the last frame) and stores
 * ceil(hblanks/16) as the frame time at 0x80064130 (33 at 30 fps); the
 * accumulated clock at 0x80055BE8 drives the timed logic. The 30 fps cap is
 * the frame-end VSync(2) in 0x80086850 (call at 0x800868BC, ra 0x800868C4).
 *  - vsync: that call becomes VSync(0) (wait for the next VBlank only).
 *    Demo record/replay (0x80018F80 != 0) keeps VSync(2): the game pins the
 *    frame time to 32 there so recorded pad streams replay identically.
 *  - dt:    ceil() per frame would run game time ~3% fast at 60 fps
 *    (17 per 16.4); the remainder is carried to the next frame instead.
 *  - The framework's guest CPU clock scale (game.toml [timing]) is gated on
 *    this feature, so a frame's game code fits in one VBlank. Device time
 *    (VBlank, HBlank counter, CD, SPU) keeps hardware rate. */
#define VSYNC_FN         0x80034A88u
#define VSYNC_FN_W       0x3C028003u   /* lui v0, 0x8003 */
#define VSYNC_RA_FRAME   0x800868C4u
#define DEMO_MODE        0x80018F80u
#define DT_ROUND_A       0x800864D0u
#define DT_ROUND_B       0x8008690Cu
#define DT_ROUND_W       0x2442000Fu   /* addiu v0, v0, 15 (then sra 4) */

#define VWAIT_FN         0x80034BD0u   /* VSync's wait loop: v_wait(target, timeout) */
#define VWAIT_FN_W       0x27BDFFE0u   /* addiu sp, sp, -0x20 */
#define VWAIT_TIMEOUT    0x80034C18u   /* "VSync: timeout" path */
#define VWAIT_TIMEOUT_W  0x3C048003u   /* lui a0, 0x8003 */

static uint32_t g_dt_rem;

/* v_wait gives up after (timeout << 15) spins of its loop. Spins are CPU
 * work, so with the guest CPU clock scaled by N they finish N times sooner
 * in guest time and VSync gives up before the VBlank. Scaling the spin
 * budget by N keeps the hardware-time timeout. */
static void fps60_vwait(struct CPUState* cpu, uint32_t address) {
    const uint32_t n = psx_mod_guest_cycle_scale();
    (void)address;
    if (n > 1u) cpu->gpr[5] *= n;
}
static void fps60_vwait_timeout(struct CPUState* cpu, uint32_t address) {
    (void)cpu; (void)address;
    psx_mod_counter_add("fps60.vsync_timeout", 1);
}

/* The CPU clock scale is held open only between gameplay frame ends. Boot,
 * menus, movies and loading keep hardware speed: their library and BIOS
 * waits count loop spins (the CD driver at boot hangs with the scale on).
 * Any VSync wait (argument >= 0) from elsewhere closes it again; VSync(-1)
 * is only a counter read (library timeouts) and leaves it alone. */
static int g_gate_open;

static void fps60_set_gate(int open) {
    if (g_gate_open == open) return;
    g_gate_open = open;
    psx_mod_set_guest_cycle_scale_gate(open);
    psx_mod_counter_add(open ? "fps60.gate_open" : "fps60.gate_close", 1);
}

static void fps60_vsync(struct CPUState* cpu, uint32_t address) {
    const int gameplay_frame = cpu->gpr[31] == VSYNC_RA_FRAME && cpu->gpr[4] == 2u &&
                               psx_mod_read_word(DEMO_MODE) == 0u;
    (void)address;
    if (!gameplay_frame) {
        if ((int32_t)cpu->gpr[4] >= 0) fps60_set_gate(0);
        return;
    }
    fps60_set_gate(1);
    cpu->gpr[4] = 0u;
    psx_mod_counter_add("fps60.vsync", 1);
    psx_mod_counter_add(psx_mod_guest_cycle_scale() > 1u ? "fps60.scaled" : "fps60.unscaled", 1);
}

/* Frame-counted logic (see below) runs on a 30 Hz tick of game time: the
 * next frame is a tick when 32 ms or more have accumulated. At 30 fps every
 * frame is one; at 60 fps every other frame. */
#define LOGIC_TICK_MS    32
static int32_t g_tick_acc;
static int g_tick = 1;

static void fps60_dt(struct CPUState* cpu, uint32_t address) {
    /* v0 = HBlank count; the game computes (v0 + 15) >> 4. */
    const uint32_t t = (cpu->gpr[2] & 0xFFFFu) + g_dt_rem;
    (void)address;
    g_dt_rem = t & 15u;
    cpu->gpr[2] = (t & ~15u) - 15u;
    g_tick_acc += (int32_t)(t >> 4);
    if (g_tick_acc >= LOGIC_TICK_MS) {
        g_tick_acc -= LOGIC_TICK_MS;
        if (g_tick_acc > LOGIC_TICK_MS) g_tick_acc = LOGIC_TICK_MS;
        g_tick = 1;
    } else {
        g_tick = 0;
    }
}

/* Weapon state machines (0x800B1E10, per weapon type via the jump table at
 * 0x800B1F80) step a counter at weapon+0x84 once per frame: firing, recoil
 * and reload phases are frame counts, so at 60 fps the gun fires twice as
 * fast. They run here on the 30 Hz logic tick instead: on other frames the
 * type dispatch is steered to its own
 * "no weapon" exit (0x800B2DD0), which returns. Before the dispatch the
 * function sets 0x800641A8 (cleared by type 1, read by the caller next
 * frame); a skipped frame restores the value the last full run left. */
#define WEAPON_SWITCH    0x800B1F8Cu
#define WEAPON_SWITCH_W  0x2443FFFFu   /* addiu v1, v0, -1 (type - 1) */
#define WEAPON_EXIT      0x800B2DD4u
#define WEAPON_EXIT_W    0x8FBF0070u   /* lw ra, 0x70(sp) */
#define WEAPON_FLAG      0x800641A8u

static int g_weapon_skipped;
static uint16_t g_weapon_flag;

static void fps60_weapon_switch(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (g_tick) return;
    cpu->gpr[2] = 0u;                 /* type 0: out of table range -> exit */
    g_weapon_skipped = 1;
    psx_mod_counter_add("fps60.weapon_skip", 1);
}
static void fps60_weapon_exit(struct CPUState* cpu, uint32_t address) {
    (void)cpu; (void)address;
    if (g_weapon_skipped) {
        psx_mod_write_half(WEAPON_FLAG, g_weapon_flag);
        g_weapon_skipped = 0;
    } else {
        g_weapon_flag = psx_mod_read_half(WEAPON_FLAG);
    }
}

/* Player physics (0x8009FDF8) mixes dt-scaled motion with per-frame terms:
 *  - gravity: vy (+0xD2) += 150 per frame (0x800A0EB0), or += the height
 *    above ground while that is under 150 (0x800A0EA4). Both scaled by
 *    dt/33 with the remainder carried, so the jump arc matches 30 fps.
 *  - eye height (+0xEA) eases toward 500 standing / 170 crouched by 1/6 of
 *    the gap per frame (0x800A0D78). Replaced by the equivalent per-dt
 *    factor 1 - (5/6)^(dt/33).
 *  - run stamina (0x800A0C5C..0x800A0D3C): a run timer 0x8004FC38 and the
 *    fatigue level 0x80019DD4 step once per frame and lock running
 *    (0x8003B66A) at 200. Runs on the 30 Hz logic tick: on other frames
 *    the three values are put back after the block. Running forward also
 *    adds 2 per frame to the run timer (0x800A06F4): only on ticks. */
#define GRAVITY_SITE     0x800A0EB0u
#define GRAVITY_W        0x24420096u   /* addiu v0, v0, 150 */
#define GRAVITY_NEAR     0x800A0EA4u
#define GRAVITY_NEAR_W   0x00431021u   /* addu v0, v0, v1 (v1 = height, < 150) */
#define EYE_EASE_SITE    0x800A0D78u
#define EYE_EASE_W       0x00822021u   /* addu a0, a0, v0 (v0 = gap / 6) */
#define STAMINA_BEGIN    0x800A0C5Cu
#define STAMINA_BEGIN_W  0x3C028005u   /* lui v0, 0x8005 */
#define STAMINA_END      0x800A0D3Cu
#define STAMINA_END_W    0x3C028006u   /* lui v0, 0x8006 */
#define RUN_TIMER        0x8004FC38u
#define RUN_TIMER_ADD    0x800A06F4u
#define RUN_TIMER_ADD_W  0x24420002u   /* addiu v0, v0, 2 */
#define FATIGUE          0x80019DD4u

static int32_t g_grav_rem;
static uint16_t g_st_timer, g_st_fatigue, g_st_run;

static int fps60_dt_ms(void) {
    int dt = (int16_t)psx_mod_read_half(DT_ADDR);
    return dt < 0 ? 0 : dt;
}
static void fps60_gravity(struct CPUState* cpu, uint32_t address) {
    int32_t g;
    (void)address;
    if (psx_mod_read_word(DEMO_MODE) != 0u) return;
    g = 150 * fps60_dt_ms() + g_grav_rem;
    g_grav_rem = g % 33;
    cpu->gpr[2] = cpu->gpr[2] + (uint32_t)(g / 33) - 150u;   /* then +150 */
}
static void fps60_gravity_near(struct CPUState* cpu, uint32_t address) {
    int32_t g;
    (void)address;
    if (psx_mod_read_word(DEMO_MODE) != 0u) return;
    g = (int32_t)cpu->gpr[3] * fps60_dt_ms() + g_grav_rem;
    g_grav_rem = g % 33;
    cpu->gpr[3] = (uint32_t)(g / 33);
}
static void fps60_eye_ease(struct CPUState* cpu, uint32_t address) {
    const int dt = fps60_dt_ms();
    (void)address;
    if (dt == 33 || psx_mod_read_word(DEMO_MODE) != 0u) return;
    {
        /* a1 = target, a0 = current (both s16 here). */
        const int32_t gap = (int32_t)(int16_t)cpu->gpr[5] - (int32_t)(int16_t)cpu->gpr[4];
        const double k = 1.0 - pow(5.0 / 6.0, (double)dt / 33.0);
        cpu->gpr[2] = (uint32_t)(int32_t)lround((double)gap * k);
    }
}
static void fps60_stamina_begin(struct CPUState* cpu, uint32_t address) {
    (void)cpu; (void)address;
    g_st_timer = psx_mod_read_half(RUN_TIMER);
    g_st_fatigue = psx_mod_read_half(FATIGUE);
    g_st_run = psx_mod_read_half(RUN_ALLOWED);
}
static void fps60_run_timer(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (!g_tick) cpu->gpr[2] -= 2u;   /* the +2 then stores the old value */
}
static void fps60_stamina_end(struct CPUState* cpu, uint32_t address) {
    (void)cpu; (void)address;
    if (g_tick) return;
    psx_mod_write_half(RUN_TIMER, g_st_timer);
    psx_mod_write_half(FATIGUE, g_st_fatigue);
    psx_mod_write_half(RUN_ALLOWED, g_st_run);
}

static void fps60_activate(void) {
    g_dt_rem = 0;
    g_tick_acc = 0;
    g_tick = 1;
    g_grav_rem = 0;
    g_weapon_skipped = 0;
    g_gate_open = 0;
    psx_mod_set_guest_cycle_scale_gate(0);   /* opened by the first gameplay frame */
}

PSX_MOD_CONSTRUCTOR(register_tenka_fps60) {
    (void)psx_mod_register_activation_plugin("tenka.fps60", fps60_activate);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.vsync", VSYNC_FN,
                                              VSYNC_FN_W, fps60_vsync);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.vsync", VWAIT_FN,
                                              VWAIT_FN_W, fps60_vwait);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.vsync", VWAIT_TIMEOUT,
                                              VWAIT_TIMEOUT_W, fps60_vwait_timeout);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", WEAPON_SWITCH,
                                              WEAPON_SWITCH_W, fps60_weapon_switch);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", WEAPON_EXIT,
                                              WEAPON_EXIT_W, fps60_weapon_exit);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", GRAVITY_SITE,
                                              GRAVITY_W, fps60_gravity);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", GRAVITY_NEAR,
                                              GRAVITY_NEAR_W, fps60_gravity_near);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", EYE_EASE_SITE,
                                              EYE_EASE_W, fps60_eye_ease);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", STAMINA_BEGIN,
                                              STAMINA_BEGIN_W, fps60_stamina_begin);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", RUN_TIMER_ADD,
                                              RUN_TIMER_ADD_W, fps60_run_timer);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", STAMINA_END,
                                              STAMINA_END_W, fps60_stamina_end);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.dt", DT_ROUND_A,
                                              DT_ROUND_W, fps60_dt);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.dt", DT_ROUND_B,
                                              DT_ROUND_W, fps60_dt);
}

/* ------------------------------------------------------------------ */
/* No aim assist. While a target is locked and more than 1000 units away,
 * 0x8008F934 compares the target's pitch (0x800376BE) with the smoothed
 * aim (0x8003B672) and, when they are within 24, adds the difference to
 * the player's pitch (+0xCC) every frame: the view is pulled back onto the
 * target vertically. Shots do not bend sideways (a shot 5 degrees off
 * misses), so this pull is the whole assist. The hook zeroes the added
 * difference; target lock-on, the lock box and everything else stay. */
#define AIM_PULL_ADD     0x8008FA00u
#define AIM_PULL_ADD_W   0x00431021u   /* addu v0, v0, v1 (v1 = pitch pull) */

static void no_aim_assist(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (cpu->gpr[3] != 0u) psx_mod_counter_add("aimassist.blocked", 1);
    cpu->gpr[3] = 0u;
}

PSX_MOD_CONSTRUCTOR(register_tenka_no_aim_assist) {
    (void)psx_mod_register_instruction_plugin("tenka.noaimassist", AIM_PULL_ADD,
                                              AIM_PULL_ADD_W, no_aim_assist);
}

/* Default keyboard and mouse map for player 1 (documented in README.md, keep
 * the two in sync). Used for a new keybinds.ini and by a reset. */
void psx_title_keyboard_defaults(PsxPlayerBinds *k, PsxPlayerBinds *alt)
{
    const PsxPlayerBinds none = {0};
    *k = none;
    k->up       = SDL_SCANCODE_W;         alt->up     = SDL_SCANCODE_UP;
    k->down     = SDL_SCANCODE_S;         alt->down   = SDL_SCANCODE_DOWN;
    k->l3       = SDL_SCANCODE_A;         /* strafe left  */
    k->r3       = SDL_SCANCODE_D;         /* strafe right */
    k->cross    = PSXKB_MOUSE_SC(1);      alt->cross  = SDL_SCANCODE_E;     /* fire */
    k->triangle = SDL_SCANCODE_SPACE;     /* jump */
    k->circle   = SDL_SCANCODE_LCTRL;     alt->circle = SDL_SCANCODE_C;     /* crouch */
    k->square   = SDL_SCANCODE_LSHIFT;    /* run */
    k->r1       = PSXKB_MOUSE_SC(3);      alt->r1     = SDL_SCANCODE_Q;     /* HUD, item panel */
    k->l1       = SDL_SCANCODE_PAGEUP;    /* look up   */
    k->l2       = SDL_SCANCODE_PAGEDOWN;  /* look down */
    k->start    = SDL_SCANCODE_RETURN;
    k->select   = SDL_SCANCODE_TAB;
}
