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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
/* windows.h clashes with names used here; this is all that is needed of it. */
__declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void*, char*, unsigned long);
#else
#include <unistd.h>
#endif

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
static double g_wheel;              /* pending wheel steps, up positive (menus) */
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
    } else if (e->type == PSX_MOD_MOUSE_WHEEL) {
        g_wheel += e->dy;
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
#define PAD_START    0x0008u
#define PAD_TRIANGLE 0x1000u
#define PAD_UP       0x0010u
#define PAD_DOWN     0x0040u

/* ---- Menu scrolling ----
 * Menus take one step per press. A wheel step becomes a short Up or Down press
 * (Left or Right on LEVEL SELECT in the main menu, see menu_kind), and a
 * direction held down repeats. Timed in VBlanks: the pad can be read several
 * times in one, and some menus run at 30 Hz. Buttons are active-low. */
#define SCROLL_DELAY  20       /* before a held direction repeats */
#define SCROLL_HALF   3        /* length of a press, and of the gap after it */
static uint32_t g_vblanks;
static void count_vblank(void) { g_vblanks++; }
static int menu_kind(void);    /* 0 no menu, 1 up / down, 2 left / right */

static int menu_scroll(uint32_t* b) {
    static int busy, dir;
    static uint32_t last, since;              /* since: of the press, or the hold */
    const int kind = menu_kind();
    const uint32_t back = kind == 2 ? PAD_LEFT : PAD_UP, on = kind == 2 ? PAD_RIGHT : PAD_DOWN;
    const uint32_t down = ~*b & (back | on);
    uint32_t held;
    if (!kind) { g_wheel = 0.0; busy = 0; last = 0; return 0; }
    if (busy && g_vblanks - since >= 2u * SCROLL_HALF) busy = 0;
    if (!busy && fabs(g_wheel) >= 1.0 && !down) {
        if (g_wheel > 5.0) g_wheel = 5.0;     /* a fast spin must not run on */
        if (g_wheel < -5.0) g_wheel = -5.0;
        dir = g_wheel > 0.0 ? 1 : -1;
        g_wheel -= dir;
        busy = 1;
        since = g_vblanks;
    }
    if (busy) {
        last = 0;
        *b |= back | on;
        if (g_vblanks - since < SCROLL_HALF) *b &= ~(dir > 0 ? back : on);
        return 1;
    }
    if (down != last) { last = down; since = g_vblanks; }
    held = g_vblanks - since;
    if (!down || held < SCROLL_DELAY ||
        (held - SCROLL_DELAY) % (2u * SCROLL_HALF) >= SCROLL_HALF) return 0;
    *b |= back | on;
    return 1;
}

/* The pause menu only closes with Start and ignores Triangle, the back button
 * of every other menu. Deliver Triangle as Start there, and hold it back until
 * it is released so that closing the menu does not also jump. */
static int pause_back(uint32_t* b) {
    static int held;
    if (*b & PAD_TRIANGLE) { held = 0; return 0; }
    if (psx_mod_read_word(LEVEL_UPDATE_FN) == LEVEL_UPDATE_W0 &&
        psx_mod_read_half(PAUSE_FLAG) != 0) {
        held = 1;
        *b &= ~PAD_START;
    }
    if (!held) return 0;
    *b |= PAD_TRIANGLE;
    return 1;
}

static int strafe_transform(const PSXModPadFrame* frame, PSXModPadOutput* out) {
    uint32_t b = out->buttons;               /* active-low */
    const int l3 = !(b & PAD_L3), r3 = !(b & PAD_R3);
    int changed = pause_back(&b);
    (void)frame;
    if (l3 || r3) {
        b |= PAD_L3 | PAD_R3;
        b &= ~PAD_R2;
        if (l3) b &= ~PAD_LEFT;
        if (r3) b &= ~PAD_RIGHT;
        changed = 1;
    }
    changed |= menu_scroll(&b);
    out->buttons = b;
    return changed;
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
    (void)psx_mod_register_vblank_plugin("tenka.strafekeys", count_vblank);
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

/* ---- Loading screens ----
 * 0x800111FC(1) puts up the spinning disc by installing 0x80010CD8 as the
 * VSync callback, 0x800111FC(0) removes it. All loads run under it: overlays,
 * front end, levels. The callback's slot in libetc's table tells whether it is
 * up. Meanwhile the emulation runs as fast as the PC allows; the game's own
 * view of time and of the CD drive does not change.
 *
 * Memory card waits get the same treatment. Before the bars of the main menu
 * slide in, 0x80018A74 has the BIOS read the whole card directory and waits
 * for it, picture frozen: 1.3 s, as on the console. The BIOS moves a sector
 * every few refreshes, so a run of card commands close together means the game
 * is waiting for the card. A single status check does not count.
 *
 * The Tenka logo (skip-logo) is LEGAL.BIN, a program of its own that only shows
 * the picture for a fixed time; it is raced through as well. */
#define VSYNC_CALLBACK   0x80036828u
#define LOADING_DRAW     0x80010CD8u
#define LOADING_DRAW_W   0x27BDFF70u   /* addiu sp, sp, -0x90 */

#define CARD_GAP         8     /* refreshes without a command that end a run */
#define LEGAL_W0         0x3C028002u   /* first two words at 0x80036888 */
#define LEGAL_W1         0x84429DB0u
enum { RACE_LOADING = 1, RACE_LOGO = 2 };

/* Several features share the runtime's one switch. */
static void race(int who, int on) {
    static int set;
    set = on ? set | who : set & ~who;
    psx_mod_set_loading_window(set & RACE_LOGO ? PSX_MOD_LOADING_HIDDEN : set != 0);
}

static int card_wait(void) {
    static uint32_t last;
    static int quiet = CARD_GAP, run;
    const uint32_t now = psx_mod_memcard_commands();
    if (now != last) {
        run = quiet < CARD_GAP ? run + 1 : 1;
        quiet = 0;
    } else if (quiet < CARD_GAP && ++quiet == CARD_GAP) {
        run = 0;
    }
    last = now;
    return run >= 2;
}

static void loading_vblank(void) {
    const int on = psx_mod_read_word(VSYNC_CALLBACK) == LOADING_DRAW &&
                   psx_mod_read_word(LOADING_DRAW) == LOADING_DRAW_W;
    static int was;
    if (on) psx_mod_counter_add("loading.vblanks", 1);
    if (on && !was) psx_mod_counter_add("loading.screens", 1);
    was = on;
    const int card = card_wait();
    if (card) psx_mod_counter_add("loading.card_vblanks", 1);
    race(RACE_LOADING, on || card);
}

static void logo_vblank(void) {
    race(RACE_LOGO, psx_mod_read_word(0x80036888u) == LEGAL_W0 &&
                    psx_mod_read_word(0x8003688Cu) == LEGAL_W1);
}
PSX_MOD_CONSTRUCTOR(register_tenka_loading) {
    (void)psx_mod_register_vblank_plugin("tenka.loading", loading_vblank);
    (void)psx_mod_register_vblank_plugin("tenka.skiplogo", logo_vblank);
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

/* ---- Level select in the main menu ----
 * The main menu (FRONT overlay, 0x8003941C, screen 3) shows three of its five
 * sliding bars: 2 START NEW GAME, 3 LOAD GAME, 4 OPTIONS. This adds bar 1 as
 * LEVEL SELECT between LOAD GAME and OPTIONS. The bars, the font, the sounds and
 * the way into a new game are the game's own; only the level number that a new
 * game sets to 0 is replaced. The cursor word has a fourth value, 3, for the new
 * entry; the game highlights and starts nothing for it.
 * All state is in guest RAM above the heap limit, so save states keep it. */
#define MENU_FRAME_FN    0x8003A7B4u   /* every main menu frame, after its input */
#define MENU_FRAME_W     0x27BDFF98u   /* addiu sp, sp, -0x68 */
#define MENU_LEAVE_FN    0x80038DC8u   /* front end shutdown, after new-game defaults */
#define MENU_LEAVE_W     0x3C048006u   /* lui a0, 0x8006 */
#define TEXT_FREE_FN     0x80015A28u
#define TEXT_MAKE_FN     0x80015548u
#define TEXT_DRAW_FN     0x800157CCu
#define MENU_SETUP_FN    0x8003A590u   /* once per main menu, before its texts are made */
#define BAR_ON_FN        0x800439C8u
#define BAR_OFF_FN       0x80043844u
#define PLAY_SOUND_FN    0x80016C08u
#define BAR_Y_STORE      0x80042BC4u   /* sh v0, 0xC(s1): y a bar slides to */
#define BAR_Y_STORE_W    0xA622000Cu
#define MENU_SCREEN      0x8005937Cu
#define MENU_CURSOR      0x80045C24u
#define MENU_FONT        0x8005FC98u
#define PAD_EDGES        0x80019EC2u
#define LEVEL_NUMBER     0x80019DCCu
#define BAR1             0x800604ACu   /* 0x800602C0 + 0x1EC */
#define BAR2_STATE       0x800606B4u
#define BAR_ID           3u            /* table row the options screen sets for itself */

#define LS_BASE   0x801F8400u
#define LS_MAGIC  (LS_BASE + 0x00u)
#define LS_TEXT   (LS_BASE + 0x04u)
#define LS_OLD    (LS_BASE + 0x08u)   /* replaced text, freed once it is off screen */
#define LS_WAIT   (LS_BASE + 0x0Cu)
#define LS_PICK   (LS_BASE + 0x10u)   /* index into LEVELS */
#define LS_CURSOR (LS_BASE + 0x14u)   /* cursor in the last frame */
#define LS_SHOWN  (LS_BASE + 0x18u)   /* what LS_TEXT says: pick, or -1 */
#define LS_START  (LS_BASE + 0x1Cu)   /* level number + 1 to start */
#define LS_STRING (LS_BASE + 0x20u)
#define LS_CUT    (LS_BASE + 0x3Cu)   /* 1 or 2: start this unreleased level */
#define LS_MAGIC_V 0x54534C31u

/* The game's own names (0x8006604C) in the order of its level list (0x80065F38). */
static const struct { uint8_t level; const char* name; } LEVELS[] = {
    {0, "HOTEL A ROOMS"}, {1, "HOTEL B BASEMENT"}, {17, "CONSTRUCTION YARD A"},
    {8, "RESEARCH A"}, {11, "RESEARCH A2"}, {2, "POWER STORAGE A"},
    {5, "POWER STORAGE A2"}, {14, "POWER STATION A"}, {15, "POWER STATION B"},
    {3, "POWER STORAGE B"}, {6, "POWER STORAGE B2"}, {9, "RESEARCH B"},
    {12, "RESEARCH B2"}, {19, "CONSTRUCTION YARD C2"}, {18, "CONSTRUCTION YARD B"},
    {10, "RESEARCH C"}, {13, "RESEARCH C2"}, {4, "POWER STORAGE C"},
    {7, "POWER STORAGE C2"}, {16, "POWER STATION C"}, {20, "SEWER A"},
    {22, "SEWER A2"}, {26, "TLC A"}, {24, "COLD STORAGE A"}, {21, "SEWER B"},
    {23, "SEWER B2"}, {27, "TLC B"}, {25, "COLD STORAGE B"},
};
#define LEVEL_COUNT_DISC ((int)(sizeof LEVELS / sizeof LEVELS[0]))

/* ---- Unreleased levels: AIRDUCT A and TEMPLE ----
 * The PS1 disc has their textures and names (levels 28 and 29) but empty level
 * files. The 1997 PC version still has the maps, in the PS1 engine's own
 * structures: only the pointers are file offsets, listed at the start of the
 * file. TLC B is started in their place; its textures are swapped for theirs
 * and its map block is overwritten with theirs before the engine reads it.
 * The maps are read from the player's own copy (cutlevels\\AIRA.BIN and
 * TEMPLE.BIN beside the program) and are never part of a release. */
#define CUT_HOST_LEVEL   27u           /* TLC B */
#define CUT_HOST_TEX     69u           /* its texture file; the two after it are theirs */
#define CUT_HOST_BLOCK   0x800D5B78u   /* its map block: name, then the header */
#define CUT_HOST_SIZE    0x615FCu
#define CUT_FLAG         0x801F8440u   /* CUT_MAGIC + 1 or 2 while one is played */
#define CUT_MAGIC        0x43555400u
#define CUT_WARP         0x801F8444u   /* 1 or 2: the pause menu's warp chose one */
#define LEVEL_EXIT_CODE  0x80064132u   /* s16; 8 = warp */
#define LEVEL_CHOSEN     0x80063580u   /* the level a warp goes to */
#define TEX_LOAD_FN      0x80075A1Cu
#define TEX_LOAD_W       0x27BDFFE8u
#define MAP_SETUP_FN     0x80078948u   /* a0 = header, a1 = texture base, a2 = name */
#define MAP_SETUP_W      0x27BDFFC0u
/* TLC B's own tables: the player's start, then the list of things to place (40
 * bytes each, the player first, word 1 zero at the end), and two lists of
 * things done in certain rooms (12 bytes each, 0xFFFF at the end). */
#define CUT_START        0x800D3C70u   /* s16 x, y, z, heading */
#define CUT_START_ROOM   0x800D48C8u   /* u16 room, u16 floor tile */
#define CUT_THINGS       0x800D48CCu
#define CUT_ROOM_LIST_A  0x800D383Cu
#define CUT_ROOM_LIST_B  0x800D3938u
/* Starting places as in the PC program's tables. */
static const struct { const char* name; const char* file; int16_t start[4]; uint16_t room, tile; } CUT_LEVELS[2] = {
    {"AIRDUCT A", "AIRA.BIN", {-8000, -376, 1875, 512}, 30, 1},
    {"TEMPLE", "TEMPLE.BIN", {4527, -2731, -4452, 0}, 29, 26},
};
static struct { uint8_t* data; uint32_t size, start, name; } g_cut[2];

static uint32_t cut_word(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
/* File: words 0 length, 1 size of the pointer list, 4 length of the name,
 * 5 number of pointers, 6.. their positions in the block; then the block. */
static int cut_valid(const uint8_t* d, uint32_t size, uint32_t* start, uint32_t* name) {
    uint32_t count, block;
    if (size < 64u || cut_word(d) > size || cut_word(d) < 64u) return 0;
    size = cut_word(d);
    *start = 4u + cut_word(d + 4);
    *name = cut_word(d + 16);
    count = cut_word(d + 20);
    if (*start >= size || (*start & 3u) || *name > 64u || (*name & 3u)) return 0;
    block = size - *start;
    if (block > CUT_HOST_SIZE || count > (*start - 24u) / 4u) return 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t at = cut_word(d + 24u + 4u * i);
        if ((at & 3u) || at > block - 4u || cut_word(d + *start + at) > block) return 0;
    }
    return 1;
}
/* <program folder>/cutlevels/<file>, opened for reading, or NULL. */
static FILE* cut_open(const char* file) {
    char path[1024];
    char* slash;
#ifdef _WIN32
    if (!GetModuleFileNameA(NULL, path, sizeof path - 40u) || !(slash = strrchr(path, '\\'))) return NULL;
    sprintf(slash + 1, "cutlevels\\%s", file);
    return fopen(path, "rb");
#else
    FILE* f;
    const ssize_t len = readlink("/proc/self/exe", path, sizeof path - 40u);
    if (len <= 0 || (size_t)len >= sizeof path - 40u) return NULL;
    path[len] = '\0';
    if (!(slash = strrchr(path, '/'))) return NULL;
    sprintf(slash + 1, "cutlevels/%s", file);
    if ((f = fopen(path, "rb")) != NULL) return f;
    /* File names are case-sensitive here: accept the lower-case name too. */
    for (char* c = slash + 11; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 'a' - 'A';
    return fopen(path, "rb");
#endif
}
static int cut_ready(int n) {
    static int tried[2];
    FILE* f;
    long size;
    if (tried[n]) return g_cut[n].data != NULL;
    tried[n] = 1;
    if (!(f = cut_open(CUT_LEVELS[n].file))) return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    if (size > 0 && size < 0x200000L && (g_cut[n].data = malloc((size_t)size)) != NULL &&
        (fread(g_cut[n].data, 1, (size_t)size, f) != (size_t)size ||
         !cut_valid(g_cut[n].data, (uint32_t)size, &g_cut[n].start, &g_cut[n].name))) {
        free(g_cut[n].data);
        g_cut[n].data = NULL;
    }
    fclose(f);
    if (!g_cut[n].data) return 0;
    g_cut[n].size = cut_word(g_cut[n].data) - g_cut[n].start;
    return 1;
}
/* 1 or 2 while an unreleased level is played, else 0. */
static uint32_t cut_playing(void) {
    const uint32_t n = psx_mod_read_word(CUT_FLAG) - CUT_MAGIC;
    return (n == 1u || n == 2u) && psx_mod_read_word(LEVEL_NUMBER) == CUT_HOST_LEVEL ? n : 0u;
}
/* The pause menu's level warp: the game holds exit code 8 from the choice until
 * the new level is up. Say which one it is: an unreleased level, or the host
 * level itself. */
static void cut_warp_vblank(void) {
    uint32_t n;
    if (psx_mod_read_word(LEVEL_UPDATE_FN) != LEVEL_UPDATE_W0 ||
        psx_mod_read_half(LEVEL_EXIT_CODE) != 8u) return;
    n = psx_mod_read_word(LEVEL_CHOSEN) == CUT_HOST_LEVEL ? psx_mod_read_word(CUT_WARP) : 0u;
    psx_mod_write_word(CUT_FLAG, n == 1u || n == 2u ? CUT_MAGIC + n : 0u);
}
/* Which mission briefing plays before a level (a0 = level number). Ask for the
 * unreleased level's own number: the game's table has none for either. */
#define BRIEFING_FN      0x800BD0ACu
#define BRIEFING_W       0x27BDFFF0u   /* addiu sp, sp, -0x10 */
static void cut_briefing(struct CPUState* cpu, uint32_t address) {
    const uint32_t n = cut_playing();
    if (n && psx_mod_read_word(address) == BRIEFING_W && cpu->gpr[4] == CUT_HOST_LEVEL)
        cpu->gpr[4] = 27u + n;
}
static void cut_textures(struct CPUState* cpu, uint32_t address) {
    const uint32_t n = cut_playing();
    if (psx_mod_read_word(address) != TEX_LOAD_W) return;
    if (!n) psx_mod_write_word(CUT_FLAG, 0);
    else if ((cpu->gpr[4] & 0xFFFFu) == CUT_HOST_TEX && cut_ready((int)n - 1)) cpu->gpr[4] += n;
}
static void cut_map(struct CPUState* cpu, uint32_t address) {
    const uint32_t n = cut_playing();
    const uint8_t *d, *b;
    if (!n || psx_mod_read_word(address) != MAP_SETUP_W || cpu->gpr[6] != CUT_HOST_BLOCK ||
        !cut_ready((int)n - 1)) return;
    d = g_cut[n - 1u].data;
    b = d + g_cut[n - 1u].start;
    for (uint32_t i = 0; i + 4u <= g_cut[n - 1u].size; i += 4u)
        psx_mod_write_word(CUT_HOST_BLOCK + i, cut_word(b + i));
    for (uint32_t i = 0, count = cut_word(d + 20); i < count; i++) {
        const uint32_t at = cut_word(d + 24u + 4u * i);
        psx_mod_write_word(CUT_HOST_BLOCK + at, CUT_HOST_BLOCK + cut_word(b + at));
    }
    for (uint32_t i = 0; i < 4u; i++)
        psx_mod_write_half(CUT_START + 2u * i, (uint16_t)CUT_LEVELS[n - 1u].start[i]);
    psx_mod_write_half(CUT_START_ROOM, CUT_LEVELS[n - 1u].room);
    psx_mod_write_half(CUT_START_ROOM + 2u, CUT_LEVELS[n - 1u].tile);
    psx_mod_write_word(CUT_THINGS + 4u, 0);
    psx_mod_write_word(CUT_ROOM_LIST_A, 0xFFFFu);
    psx_mod_write_word(CUT_ROOM_LIST_B, 0xFFFFu);
    cpu->gpr[4] = CUT_HOST_BLOCK + g_cut[n - 1u].name;
    psx_mod_counter_add("cutlevel.loaded", 1);
}

/* What the menu offers: the disc's levels, then the unreleased ones found. */
static int level_count(void) {
    return LEVEL_COUNT_DISC + cut_ready(0) + cut_ready(1);
}
static int level_cut(int pick) {       /* 0, or 1 / 2 for an unreleased level */
    if (pick < LEVEL_COUNT_DISC) return 0;
    return pick == LEVEL_COUNT_DISC && cut_ready(0) ? 1 : 2;
}
static const char* level_name(int pick) {
    const int cut = level_cut(pick);
    return cut ? CUT_LEVELS[cut - 1].name : LEVELS[pick].name;
}

static int menu_resident(void) {
    return psx_mod_read_word(OVERLAY_BASE) == FRONT_W0 &&
           psx_mod_read_word(MENU_FRAME_FN) == MENU_FRAME_W;
}

static uint32_t guest(struct CPUState* cpu, uint32_t fn, uint32_t a0, uint32_t a1,
                      uint32_t a2, uint32_t a3) {
    return psx_mod_call_guest(cpu, fn, cpu->gpr[31], a0, a1, a2, a3);
}

static void menu_level_text(struct CPUState* cpu, int shown) {
    const char* s = shown < 0 ? "LEVEL SELECT" : level_name(shown);
    uint32_t i, text;
    for (i = 0; s[i]; i++) psx_mod_write_byte(LS_STRING + i, (uint8_t)s[i]);
    psx_mod_write_byte(LS_STRING + i, 0);
    text = guest(cpu, TEXT_MAKE_FN, MENU_FONT, LS_STRING, 0, 0);
    psx_mod_write_word(LS_OLD, psx_mod_read_word(LS_TEXT));
    psx_mod_write_word(LS_WAIT, 3);
    psx_mod_write_word(LS_TEXT, text);
    psx_mod_write_word(LS_SHOWN, (uint32_t)shown);
}

static void menu_frame(struct CPUState* cpu, uint32_t address) {
    const uint32_t sp = cpu->gpr[29];
    int prev, cur, pick, want, on;
    uint32_t edges, text, ot;
    (void)address;
    if (!menu_resident() || psx_mod_read_word(MENU_SCREEN) != 3u) {
        /* Leaving: the screen number has changed, the bars are sliding out. */
        if (!menu_resident() || psx_mod_read_word(LS_MAGIC) != LS_MAGIC_V ||
            !psx_mod_read_word(LS_TEXT)) return;
    }
    if (psx_mod_read_word(LS_MAGIC) != LS_MAGIC_V) {
        for (uint32_t a = LS_BASE; a < LS_BASE + 0x40u; a += 4u) psx_mod_write_word(a, 0);
        psx_mod_write_word(LS_MAGIC, LS_MAGIC_V);
    }
    cur = (int)psx_mod_read_word(MENU_CURSOR);
    if (!psx_mod_read_word(LS_TEXT)) {      /* the menu has just been set up */
        psx_mod_write_word(LS_START, 0);
        psx_mod_write_word(LS_OLD, 0);
        psx_mod_write_word(LS_CURSOR, (uint32_t)cur);
        menu_level_text(cpu, cur == 3 ? (int)psx_mod_read_word(LS_PICK) : -1);
        psx_mod_write_half(0x8005FF10u + 2u * BAR_ID,
                           psx_mod_read_half(psx_mod_read_word(LS_TEXT)));
        psx_mod_write_half(0x8005FDB8u + 2u * BAR_ID, 0xC8);
        psx_mod_write_half(0x80045E38u + 2u * BAR_ID, 0x32);
        psx_mod_write_byte(0x80045CD8u + 4u * BAR_ID, 0);
        psx_mod_write_byte(0x80045CD9u + 4u * BAR_ID, 0xA0);
        psx_mod_write_byte(0x80045CDAu + 4u * BAR_ID, 0x80);
        psx_mod_write_half(BAR1 + 4u, BAR_ID);
        psx_mod_write_word(BAR1 + 0x1Cu, 3);
    }
    prev = (int)psx_mod_read_word(LS_CURSOR);
    pick = (int)psx_mod_read_word(LS_PICK);
    if (pick < 0 || pick >= level_count()) pick = 0;
    edges = psx_mod_read_half(PAD_EDGES);
    /* The game has moved the cursor through 0, 1, 2; the order here is 0, 1, 3, 2. */
    if ((edges & 0x5000u) == 0x4000u) cur = prev == 0 ? 1 : prev == 1 ? 3 : prev == 3 ? 2 : 0;
    if ((edges & 0x5000u) == 0x1000u) cur = prev == 0 ? 2 : prev == 2 ? 3 : prev == 3 ? 1 : 0;
    psx_mod_write_word(MENU_CURSOR, (uint32_t)cur);
    psx_mod_write_word(LS_CURSOR, (uint32_t)cur);
    if (cur == 3 && psx_mod_read_word(BAR2_STATE) != 2u && (edges & 0xA000u) && prev == 3) {
        pick = (pick + ((edges & 0x2000u) ? 1 : level_count() - 1)) % level_count();
        psx_mod_write_word(LS_PICK, (uint32_t)pick);
        psx_mod_write_word(sp + 0x10u, 0xF);
        psx_mod_write_word(sp + 0x14u, 4);
        psx_mod_write_word(sp + 0x18u, 0xFFFFFFFFu);
        (void)guest(cpu, PLAY_SOUND_FN, 0, 0x1024, 0xFF, 0xF);
    }
    /* X or START: the game has played its sound and sent the bars out, which it
     * does only once the menu is ready. Take its own new-game way out. */
    if (cur == 3 && (edges & 0x840u) && psx_mod_read_word(BAR2_STATE) == 2u &&
        psx_mod_read_word(MENU_SCREEN) == 3u) {
        const int cut = level_cut(pick);
        psx_mod_write_word(LS_START, 1u + (cut ? CUT_HOST_LEVEL : LEVELS[pick].level));
        psx_mod_write_word(LS_CUT, (uint32_t)cut);
        psx_mod_write_half(sp + 0x3F8u, 1);
    }
    if (psx_mod_read_word(LS_OLD)) {
        const uint32_t wait = psx_mod_read_word(LS_WAIT);
        if (wait) psx_mod_write_word(LS_WAIT, wait - 1u);
        else {
            (void)guest(cpu, TEXT_FREE_FN, psx_mod_read_word(LS_OLD), 0, 0, 0);
            psx_mod_write_word(LS_OLD, 0);
        }
    }
    want = cur == 3 ? pick : -1;
    if (want != (int)psx_mod_read_word(LS_SHOWN) && !psx_mod_read_word(LS_OLD)) {
        menu_level_text(cpu, want);
        /* New width; a nudge makes the bar rebuild its shape for it. */
        psx_mod_write_half(BAR1 + 0x12u, psx_mod_read_half(psx_mod_read_word(LS_TEXT)));
        psx_mod_write_half(BAR1 + 6u, (uint16_t)(psx_mod_read_half(BAR1 + 6u) + 16u));
    }
    on = cur == 3;
    text = psx_mod_read_word(LS_TEXT);
    ot = 0x8005DD60u + 40u * psx_mod_read_half(0x80044FB6u) - 0x10u;
    psx_mod_write_word(sp + 0x10u, psx_mod_read_word(on ? 0x8005DD34u : 0x8005DF44u));
    if (text)
        (void)guest(cpu, TEXT_DRAW_FN, ot, text,
                    (uint32_t)((int16_t)psx_mod_read_half(BAR1 + 6u) >> 3),
                    (uint32_t)(int32_t)(int16_t)psx_mod_read_half(BAR1 + 8u));
    if (psx_mod_read_word(BAR1 + 0x1Cu) == 1u)
        (void)guest(cpu, on ? BAR_ON_FN : BAR_OFF_FN, 1, 0, 0, 0);
}

static void menu_drop_texts(struct CPUState* cpu) {
    const uint32_t text = psx_mod_read_word(LS_TEXT), old = psx_mod_read_word(LS_OLD);
    psx_mod_write_word(LS_TEXT, 0);
    psx_mod_write_word(LS_OLD, 0);
    if (text) (void)guest(cpu, TEXT_FREE_FN, text, 0, 0, 0);
    if (old) (void)guest(cpu, TEXT_FREE_FN, old, 0, 0, 0);
}

/* The menu is being set up again (first time, or back from another screen). */
static void menu_setup(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (!menu_resident() || psx_mod_read_word(LS_MAGIC) != LS_MAGIC_V) return;
    menu_drop_texts(cpu);
}

static void menu_leave(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (!menu_resident() || psx_mod_read_word(MENU_LEAVE_FN) != MENU_LEAVE_W ||
        psx_mod_read_word(LS_MAGIC) != LS_MAGIC_V) return;
    menu_drop_texts(cpu);
    psx_mod_write_word(CUT_FLAG, 0);
    if (psx_mod_read_word(LS_START)) {
        psx_mod_write_word(LEVEL_NUMBER, psx_mod_read_word(LS_START) - 1u);
        if (psx_mod_read_word(LS_CUT)) psx_mod_write_word(CUT_FLAG, CUT_MAGIC + psx_mod_read_word(LS_CUT));
    }
    psx_mod_write_word(LS_START, 0);
    if (psx_mod_read_word(MENU_CURSOR) == 3u) psx_mod_write_word(MENU_CURSOR, 0);
}

/* Four rows between the title and the "X - SELECT" line instead of three. */
static void menu_bar_y(struct CPUState* cpu, uint32_t address) {
    static const uint8_t row_of_bar[5] = {0, 2, 0, 1, 3};
    const uint32_t bar = (cpu->gpr[17] - 0x800602C0u) / 0x1ECu;
    (void)address;
    if (bar < 1u || bar > 4u || psx_mod_read_word(MENU_SCREEN) != 3u) return;
    cpu->gpr[2] = cpu->gpr[4] + cpu->gpr[3] * (165u + 85u * row_of_bar[bar]) / 100u;
}

PSX_MOD_CONSTRUCTOR(register_tenka_level_select) {
    (void)psx_mod_register_function_entry_plugin("tenka.levelselect", MENU_FRAME_FN, menu_frame);
    (void)psx_mod_register_function_entry_plugin("tenka.levelselect", MENU_SETUP_FN, menu_setup);
    (void)psx_mod_register_function_entry_plugin("tenka.levelselect", MENU_LEAVE_FN, menu_leave);
    (void)psx_mod_register_function_entry_plugin("tenka.levelselect", TEX_LOAD_FN, cut_textures);
    (void)psx_mod_register_function_entry_plugin("tenka.levelselect", MAP_SETUP_FN, cut_map);
    (void)psx_mod_register_vblank_plugin("tenka.levelselect", cut_warp_vblank);
    (void)psx_mod_register_function_entry_plugin("tenka.levelselect", BRIEFING_FN, cut_briefing);
    (void)psx_mod_register_instruction_plugin("tenka.levelselect", BAR_Y_STORE, BAR_Y_STORE_W,
                                              menu_bar_y);
}

/* ---- Hidden pause menu entries ----
 * The pause menu (0x800A87B4) always contains LEVEL WARP and ALL WEAPONS; two
 * halfwords decide whether they are shown. */
#define PAUSE_MENU_CODE   0x800A8A2Cu
#define PAUSE_MENU_CODE_W 0x263162C6u  /* addiu s1, s1, 0x62C6 */

static void pause_cheats_vblank(void) {
    if (psx_mod_read_word(PAUSE_MENU_CODE) != PAUSE_MENU_CODE_W) return;
    if (psx_mod_read_half(0x800662C6u) == 0u) psx_mod_write_half(0x800662C6u, 1);
    if (psx_mod_read_half(0x800662C8u) == 0u) psx_mod_write_half(0x800662C8u, 1);
}

/* LEVEL WARP's list. The game shows 8 of 28 names, stops at both ends and
 * ignores the pad for 12 frames after each step. Step for it instead: every
 * press counts, the ends wrap around, and the unreleased levels follow the
 * others (the game's own order table continues with them: 28, 29). */
#define WARP_FRAME_FN   0x800A5E8Cu   /* the list's input, once per frame */
#define WARP_FRAME_W    0x3C028006u
#define WARP_PICK_FN    0x800A5BC0u   /* X on a name */
#define WARP_PICK_W     0x3C028004u
#define WARP_BUILD_FN   0x800A5C74u   /* makes the texts for the names shown */
#define WARP_ORDER      0x80065F38u   /* u32 level numbers in list order */
#define WARP_AVAILABLE  0x80065BC4u   /* u16 per level number */
#define WARP_TOP        0x8003A0C8u   /* s16 first name shown */
#define WARP_ROW        0x80039ED8u   /* s16 1..8 */
#define WARP_TEXTS      0x80039F1Cu   /* text pointers, title first */
#define WARP_TEXT_COUNT 0x80039EDAu   /* s16 */
#define WARP_WAIT       0x800662DAu   /* s16 frames until the pad counts again */
#define WARP_ROWS       8
#define PLAYER_LIFE     0x80019DD0u   /* s16, 100 in a new game */
#define PLAYER_SHIELD   0x80019DD2u   /* s16, 200 in a new game */

static int warp_cut(int n) {
    return psx_mod_feature_active("scus-94409.controls", "level-select") && cut_ready(n);
}
static void warp_frame(struct CPUState* cpu, uint32_t address) {
    const uint32_t edges = psx_mod_read_half(PAD_EDGES), sp = cpu->gpr[29], ra = cpu->gpr[31];
    const int a = warp_cut(0), t = warp_cut(1), total = LEVEL_COUNT_DISC + a + t;
    int top = (int16_t)psx_mod_read_half(WARP_TOP), old = top, pos;
    if (psx_mod_read_word(address) != WARP_FRAME_W) return;
    psx_mod_write_word(WARP_ORDER + 4u * 28u, a ? 28u : 29u);
    psx_mod_write_word(WARP_ORDER + 4u * 29u, 29u);
    /* The game marks these two as not available: dimmed, and refused. */
    psx_mod_write_half(WARP_AVAILABLE + 2u * 28u, (uint16_t)a);
    psx_mod_write_half(WARP_AVAILABLE + 2u * 29u, (uint16_t)t);
    psx_mod_write_half(WARP_WAIT, 0);
    if ((edges & 0x5000u) != 0x1000u && (edges & 0x5000u) != 0x4000u) return;
    psx_mod_write_half(PAD_EDGES, (uint16_t)(edges & ~0x5000u));   /* done here */
    pos = top + (int16_t)psx_mod_read_half(WARP_ROW) - 1 + ((edges & 0x4000u) ? 1 : -1);
    pos = pos < 0 ? total - 1 : pos >= total ? 0 : pos;
    if (pos < top) top = pos;
    if (pos >= top + WARP_ROWS) top = pos - WARP_ROWS + 1;
    cpu->gpr[29] = sp - 0x40u;                /* room for stack arguments */
    if (top != old) {
        const int count = (int16_t)psx_mod_read_half(WARP_TEXT_COUNT);
        for (int i = 0; i < count && i <= WARP_ROWS; i++)
            (void)guest(cpu, TEXT_FREE_FN, psx_mod_read_word(WARP_TEXTS + 4u * (uint32_t)i), 0, 0, 0);
        psx_mod_write_half(WARP_TEXT_COUNT, 0);
        psx_mod_write_half(WARP_TOP, (uint16_t)top);
        (void)guest(cpu, WARP_BUILD_FN, 0, 0, 0, 0);
    }
    psx_mod_write_half(WARP_ROW, (uint16_t)(pos - top + 1));
    psx_mod_write_word(cpu->gpr[29] + 0x10u, 0xF);
    psx_mod_write_word(cpu->gpr[29] + 0x14u, 1);
    psx_mod_write_word(cpu->gpr[29] + 0x18u, 0xFFFFFFFFu);
    (void)guest(cpu, PLAY_SOUND_FN, 0x10, 0xE00, 0x7D, 0xF);
    cpu->gpr[29] = sp;
    cpu->gpr[31] = ra;
}
static void warp_pick(struct CPUState* cpu, uint32_t address) {
    const uint32_t at = WARP_ORDER + 4u * (uint32_t)((int16_t)psx_mod_read_half(WARP_TOP) +
                                                     (int16_t)psx_mod_read_half(WARP_ROW) - 1);
    uint32_t level;
    (void)cpu;
    if (psx_mod_read_word(address) != WARP_PICK_W) return;
    level = psx_mod_read_word(at);
    psx_mod_write_word(CUT_WARP, level == 28u ? 1u : level == 29u ? 2u : 0u);
    /* The game carries both over; a warp starts afresh. Weapons are kept. */
    psx_mod_write_half(PLAYER_LIFE, 100);
    psx_mod_write_half(PLAYER_SHIELD, 200);
    /* The game goes on to read the level here; warp_frame puts it back. */
    if (level == 28u || level == 29u) psx_mod_write_word(at, CUT_HOST_LEVEL);
}

static int menu_kind(void) {
    if (psx_mod_read_word(LEVEL_UPDATE_FN) == LEVEL_UPDATE_W0)
        return psx_mod_read_half(PAUSE_FLAG) != 0;
    if (!menu_resident()) return 0;
    return psx_mod_read_word(MENU_SCREEN) == 3u && psx_mod_read_word(LS_MAGIC) == LS_MAGIC_V &&
           psx_mod_read_word(LS_TEXT) && psx_mod_read_word(MENU_CURSOR) == 3u ? 2 : 1;
}
/* Test only: wheel steps without a focused window. */
static int wheel_command(const char* args, char* reply, int cap) {
    g_wheel += atof(args ? args : "");
    return snprintf(reply, (size_t)cap, "ok") > 0;
}

PSX_MOD_CONSTRUCTOR(register_tenka_pause_cheats) {
    (void)psx_mod_register_vblank_plugin("tenka.pausecheats", pause_cheats_vblank);
    (void)psx_mod_register_function_entry_plugin("tenka.pausecheats", WARP_FRAME_FN, warp_frame);
    (void)psx_mod_register_function_entry_plugin("tenka.pausecheats", WARP_PICK_FN, warp_pick);
    if (getenv("PSX_DEBUG_SERVER")) (void)psx_mod_register_command("tenka.wheel", wheel_command);
}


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

/* The near walls' corners keep their fractions here. The game transforms them
 * to whole camera units (0x8002A390), cuts them at z = 8 (0x80029820) and
 * halves their edges (0x800C13E0), rounding down each time; a neighbour the
 * GTE projects keeps its fraction. The same corner then lands up to a pixel
 * apart and the background shows through a thin crack. A note belongs to the
 * address of the point and counts only while the game's whole numbers there
 * are the ones it was made for. */
#define XFORM_FN    0x8002A390u
#define XFORM_W0    0xC8800000u   /* lwc2 $0, 0(a0) */
#define NEARCUT_FN  0x80029820u
#define NEARCUT_W0  0x48864000u   /* mtc2 a2, IR0 */
#define HALVE_FN    0x800C13E0u
#define HALVE_W0    0x3C0E1F80u   /* lui t6, 0x1F80 */
#define NEAR_POINTS 0x1F800180u   /* 16 bytes each: s32 x, y, z */

typedef struct { uint32_t at; int32_t i[3]; int loose; double f[3]; } NearPoint;
static NearPoint g_near_points[128];
static NearPoint* near_point_slot(uint32_t at) { return &g_near_points[(at >> 3) & 127u]; }

/* The exact point at an address, or the game's own whole numbers. */
static int near_point_get(uint32_t at, double f[3]) {
    const NearPoint* n = near_point_slot(at);
    int ok = n->at == at;
    for (uint32_t k = 0; k < 3u; ++k) {
        const int32_t v = (int32_t)psx_mod_read_word(at + 4u * k);
        /* The cut's own rounding is the GTE's: accept what is close to it. */
        if (ok && (n->loose ? fabs(n->f[k] - v) > 3.0 : n->i[k] != v)) ok = 0;
        f[k] = v;
    }
    if (ok) for (int k = 0; k < 3; ++k) f[k] = n->f[k];
    return ok;
}

static void near_point_transform(struct CPUState* cpu, uint32_t address) {
    const uint32_t* c = cpu->gte_ctrl;
    const uint32_t v = cpu->gpr[4], at = cpu->gpr[5];
    const uint32_t xy = psx_mod_read_word(v);
    const int64_t x = (int16_t)xy, y = (int16_t)(xy >> 16), z = (int16_t)psx_mod_read_half(v + 4u);
    const int64_t r[3][3] = {
        {(int16_t)c[0], (int16_t)(c[0] >> 16), (int16_t)c[1]},
        {(int16_t)(c[1] >> 16), (int16_t)c[2], (int16_t)(c[2] >> 16)},
        {(int16_t)c[3], (int16_t)(c[3] >> 16), (int16_t)c[4]}};
    NearPoint* n = near_point_slot(at);
    (void)address;
    n->at = at; n->loose = 0;
    for (int k = 0; k < 3; ++k) {
        const int64_t m = ((int64_t)(int32_t)c[5 + k] << 12) + r[k][0] * x + r[k][1] * y + r[k][2] * z;
        n->i[k] = (int32_t)(m >> 12);
        n->f[k] = (double)m / 4096.0;
    }
}

static void near_point_cut(struct CPUState* cpu, uint32_t address) {
    double a[3], b[3], t;
    const uint32_t at = psx_mod_read_word(cpu->gpr[29] + 0x10u);
    NearPoint* n = near_point_slot(at);
    (void)address;
    if (n->at == at) n->at = 0;
    if (!near_point_get(cpu->gpr[4], a) || !near_point_get(cpu->gpr[5], b) || a[2] == b[2]) return;
    t = (a[2] - 8.0) / (a[2] - b[2]);
    if (!(t >= 0.0 && t <= 1.0) || fabs(t * 4096.0 - (double)(int32_t)cpu->gpr[7]) > 512.0) return;
    n->at = at; n->loose = 1;
    for (int k = 0; k < 3; ++k) n->f[k] = a[k] + t * (b[k] - a[k]);
}

static void near_point_halve(struct CPUState* cpu, uint32_t address) {
    const uint32_t a = NEAR_POINTS + (cpu->gpr[4] << 4), b = NEAR_POINTS + (cpu->gpr[5] << 4);
    const uint32_t at = NEAR_POINTS + (cpu->gpr[6] << 4);
    double fa[3], fb[3];
    int32_t sum[3];
    int known;
    NearPoint* n = near_point_slot(at);
    (void)address;
    known = near_point_get(a, fa);
    known &= near_point_get(b, fb);
    for (uint32_t k = 0; k < 3u; ++k)
        sum[k] = (int32_t)(psx_mod_read_word(a + 4u * k) + psx_mod_read_word(b + 4u * k)) >> 1;
    n->at = known ? at : 0u; n->loose = 0;
    for (int k = 0; k < 3; ++k) { n->i[k] = sum[k]; n->f[k] = (fa[k] + fb[k]) / 2.0; }
}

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
    double exact[3];
    const int noted = near_point_get(a0, exact);
    if (noted) psx_mod_counter_add("proj.exact", 1);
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
    /* A corner cut at z = 8 is good too once its fractions are known. */
    if ((z >= 9 || (noted && exact[2] >= 7.5)) && px == (int32_t)px && py == (int32_t)py) {
        const double ex = exact[0] * H / exact[2] + cx, ey = exact[1] * H / exact[2] + cy;
        if (!clamped)
            (void)psx_mod_pgxp_publish_gpr_vertex(cpu, 2, ex, ey, exact[2]);
        else if (psx_mod_pgxp_publish_gpr_vertex_unclamped(cpu, 2, ex, ey, exact[2]))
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
    (void)psx_mod_pgxp_publish_gpr_projection(cpu, 2, (exact[0] * H) + cx * exact[2],
                                              (exact[1] * H) + cy * exact[2], exact[2],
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

/* The cut at z = 8 of textured, shaded walls (0x80081110, most of the scenery)
 * has one corner pair to blend but two cases: which of the two is in front.
 * It swaps the positions to suit and forgets to swap colours and texture
 * coordinates, so in one case the cut corner gets those of the wrong end: the
 * wall beside the player was smeared with streaks (the other three versions
 * of the routine are right). The share of the second end follows from the
 * depths; swap the ends when the game's weights are the other way round. */
#define NEAR_RGB        0x800661F4u   /* pointers: 4 bytes per corner */
#define NEAR_UV         0x800661F8u

static void near_cut_blend(struct CPUState* cpu, uint32_t ra) {
    const int uv = ra == 0x8008139Cu || ra == 0x80081554u;
    const uint32_t base = psx_mod_read_word(uv ? NEAR_UV : NEAR_RGB);
    const uint32_t a = cpu->gpr[4], b = cpu->gpr[5];
    const uint32_t ia = (a - base) >> 2, ib = (b - base) >> 2;
    int32_t za, zb, want;
    if (ia > 15u || ib > 15u) return;
    za = (int32_t)psx_mod_read_word(NEAR_POINTS + 16u * ia + 8u);
    zb = (int32_t)psx_mod_read_word(NEAR_POINTS + 16u * ib + 8u);
    if (za == zb) return;
    want = (int32_t)(((int64_t)za - 8) * 4096 / ((int64_t)za - zb));
    if (abs((int32_t)cpu->gpr[7] - want) <= abs((int32_t)cpu->gpr[6] - want)) return;
    cpu->gpr[4] = b;
    cpu->gpr[5] = a;
    psx_mod_counter_add("proj.cut_ends_swapped", 1);
}

static void clip_uv_call(struct CPUState* cpu, uint32_t address) {
    (void)address;
    const uint32_t ra = cpu->gpr[31];
    if (ra == 0x80081364u || ra == 0x8008139Cu || ra == 0x8008151Cu || ra == 0x80081554u) {
        near_cut_blend(cpu, ra);
        return;
    }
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

/* ---- Corners that should be one ----
 * The levels were exported to whole units room by room: hundreds of corners a
 * level that belong together lie 1 (rarely 2) units apart, and next to none 3
 * to 8. The walls between them do not meet and the background shows through a
 * hairline. Merge them in the loaded level. Corner list: 8 bytes each (s16 x,
 * y, z); rooms (48 bytes, objects from +8 up to +0xA), objects (44 bytes, +2
 * polygon count, +0x28 polygons), polygons (12 bytes, four s16 corners at +4).
 * A new level or a loaded state brings the original corners back: some of them
 * are looked at every refresh, and the merge is made again. */
#define WELD_ROOMS    0x80052124u
#define WELD_OBJECTS  0x800559B4u
#define WELD_LEVEL    0x800595B8u
#define WELD_REACH    2
#define WELD_MAX      20000
#define WELD_SAMPLES  64

typedef struct { int16_t p[3]; uint16_t index; } WeldCorner;
static WeldCorner g_weld[WELD_MAX];
static uint8_t g_weld_used[WELD_MAX], g_weld_done[WELD_MAX];
static struct { uint32_t at, xy, z; } g_weld_sample[WELD_SAMPLES];
static uint32_t g_weld_corners;
static int g_weld_wait;

static int weld_ram(uint32_t a) { return a >= 0x80010000u && a < 0x801FF000u && !(a & 3u); }
static int weld_order(const void* a, const void* b) {
    const WeldCorner* p = (const WeldCorner*)a; const WeldCorner* q = (const WeldCorner*)b;
    for (int k = 0; k < 3; ++k) if (p->p[k] != q->p[k]) return p->p[k] < q->p[k] ? -1 : 1;
    return (int)p->index - (int)q->index;
}

static uint32_t weld_corner_list(void) {
    const uint32_t level = psx_mod_read_word(WELD_LEVEL);
    const uint32_t list = weld_ram(level) ? psx_mod_read_word(level + 0x1Cu) : 0u;
    return weld_ram(list) ? list : 0u;
}

static void weld_level(uint32_t corners) {
    const uint32_t rooms = psx_mod_read_word(WELD_ROOMS), objects = psx_mod_read_word(WELD_OBJECTS);
    int n = 0, moved = 0;
    if (!weld_ram(rooms) || !weld_ram(objects)) return;
    memset(g_weld_used, 0, sizeof g_weld_used);
    memset(g_weld_done, 0, sizeof g_weld_done);
    for (uint32_t r = 0; r < 400u && weld_ram(rooms + 48u * r); ++r) {
        const int first = (int16_t)psx_mod_read_half(rooms + 48u * r + 8u);
        const int end = (int16_t)psx_mod_read_half(rooms + 48u * r + 10u);
        if (first < 0 || end < first || end > 6000) break;
        for (int o = first; o < end; ++o) {
            const uint32_t object = objects + 44u * (uint32_t)o;
            uint32_t count, polygon;
            if (!weld_ram(object)) break;
            count = psx_mod_read_half(object + 2u);
            polygon = psx_mod_read_word(object + 0x28u);
            if (count > 2000u || !weld_ram(polygon) || !weld_ram(polygon + 12u * count)) continue;
            for (uint32_t i = 0; i < count; ++i, polygon += 12u)
                for (uint32_t v = 0; v < 4u; ++v) {
                    const int index = (int16_t)psx_mod_read_half(polygon + 4u + 2u * v);
                    if (index >= 0 && index < WELD_MAX && weld_ram(corners + 8u * (uint32_t)index))
                        g_weld_used[index] = 1;
                }
        }
    }
    for (int i = 0; i < WELD_MAX; ++i) {
        if (!g_weld_used[i]) continue;
        for (uint32_t k = 0; k < 3u; ++k)
            g_weld[n].p[k] = (int16_t)psx_mod_read_half(corners + 8u * (uint32_t)i + 2u * k);
        g_weld[n++].index = (uint16_t)i;
    }
    if (n < 100) return;                       /* not a level yet */
    qsort(g_weld, (size_t)n, sizeof g_weld[0], weld_order);
    for (int i = 0; i < n; ++i) {
        if (g_weld_done[i]) continue;
        for (int j = i + 1; j < n && g_weld[j].p[0] - g_weld[i].p[0] <= WELD_REACH; ++j) {
            const int dy = g_weld[j].p[1] - g_weld[i].p[1], dz = g_weld[j].p[2] - g_weld[i].p[2];
            if (g_weld_done[j] || abs(dy) > WELD_REACH || abs(dz) > WELD_REACH) continue;
            g_weld_done[j] = 1;
            if (g_weld[j].p[0] == g_weld[i].p[0] && !dy && !dz) continue;
            for (uint32_t k = 0; k < 3u; ++k)
                psx_mod_write_half(corners + 8u * g_weld[j].index + 2u * k, (uint16_t)g_weld[i].p[k]);
            ++moved;
        }
    }
    for (int i = 0; i < WELD_SAMPLES; ++i) {
        const uint32_t at = corners + 8u * g_weld[(int64_t)i * n / WELD_SAMPLES].index;
        g_weld_sample[i].at = at;
        g_weld_sample[i].xy = psx_mod_read_word(at);
        g_weld_sample[i].z = psx_mod_read_half(at + 4u);
    }
    /* Always one moved corner more: a state saved before the merge differs
     * from the merged level in little else. */
    for (int i = 0, s = 0; i < n && s < WELD_SAMPLES / 2; ++i) {
        const uint32_t at = corners + 8u * g_weld[i].index;
        if ((int16_t)psx_mod_read_half(at) == g_weld[i].p[0] &&
            (int16_t)psx_mod_read_half(at + 2u) == g_weld[i].p[1] &&
            (int16_t)psx_mod_read_half(at + 4u) == g_weld[i].p[2]) continue;
        g_weld_sample[s].at = at;
        g_weld_sample[s].xy = psx_mod_read_word(at);
        g_weld_sample[s++].z = psx_mod_read_half(at + 4u);
    }
    g_weld_corners = corners;
    psx_mod_counter_add("weld.levels", 1);
    psx_mod_counter_add("weld.corners", (uint64_t)moved);
}

static void weld_vblank(void) {
    uint32_t corners;
    int changed = 0;
    if (g_weld_wait > 0) { --g_weld_wait; return; }
    if (psx_mod_read_word(LEVEL_UPDATE_FN) != LEVEL_UPDATE_W0) { g_weld_corners = 0; return; }
    corners = weld_corner_list();
    if (!corners || !weld_ram(psx_mod_read_word(PLAYER_PTR))) { g_weld_corners = 0; return; }
    if (corners == g_weld_corners) {
        for (int i = 0; i < WELD_SAMPLES; ++i)
            changed += psx_mod_read_word(g_weld_sample[i].at) != g_weld_sample[i].xy ||
                       psx_mod_read_half(g_weld_sample[i].at + 4u) != g_weld_sample[i].z;
        if (changed < WELD_SAMPLES / 4) return;
    }
    weld_level(corners);
    g_weld_wait = 30;
}

static void precise_activate(void) {
    (void)psx_mod_set_function_replacement(PROJ_FN, precise_projection);
}

PSX_MOD_CONSTRUCTOR(register_tenka_precise_geometry) {
    (void)psx_mod_register_activation_plugin("tenka.precisegeometry", precise_activate);
    (void)psx_mod_register_vblank_plugin("tenka.precisegeometry", weld_vblank);
    (void)psx_mod_register_instruction_plugin("tenka.precisegeometry.clip", XFORM_FN, XFORM_W0,
                                              near_point_transform);
    (void)psx_mod_register_instruction_plugin("tenka.precisegeometry.clip", NEARCUT_FN, NEARCUT_W0,
                                              near_point_cut);
    (void)psx_mod_register_instruction_plugin("tenka.precisegeometry.clip", HALVE_FN, HALVE_W0,
                                              near_point_halve);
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
 * so the test reads X > -margin. Identity at 4:3 (margin 0).
 * The box is the doorway a room is seen through. Where part of it is behind the
 * camera the GTE's X is meaningless, so doorways beside the player passed the
 * test and their rooms were painted over the wall that hides them. The original
 * picture ends just before that; the wide one showed floors and walls of other
 * rooms at its edges. bbox_outside_view therefore tests the box against the
 * edges of the wide view in camera space, where corners behind the camera count
 * correctly. It only says yes when no part of the box can be on the screen. */
static const uint32_t BBOX_LEFT_SITES[8][2] = {
    {0x8007B6DCu, 0x1C400023u}, {0x8007B6ECu, 0x1C40001Fu},
    {0x8007B6FCu, 0x1C40001Bu}, {0x8007B70Cu, 0x1C400017u},
    {0x8007B71Cu, 0x1C400013u}, {0x8007B734u, 0x1C40000Du},
    {0x8007B74Cu, 0x1C400007u}, {0x8007B764u, 0x18400002u},
};
#define BBOX_SPARE     150           /* the game widens every box by this too */
#define BBOX_SCREEN_W  0x80019E0Au

static int bbox_outside_view(const struct CPUState* cpu, int32_t m) {
    const uint32_t* c = cpu->gte_ctrl;
    const int64_t r11 = (int16_t)c[0], r12 = (int16_t)(c[0] >> 16), r13 = (int16_t)c[1];
    const int64_t r31 = (int16_t)c[3], r32 = (int16_t)(c[3] >> 16), r33 = (int16_t)c[4];
    const int64_t h = (uint16_t)c[26], centre = (int32_t)c[24] >> 16;
    const int64_t left = centre + m + 8;    /* a few pixels to spare on both sides */
    const int64_t right = centre - (int16_t)psx_mod_read_half(BBOX_SCREEN_W) - m - 8;
    /* The list entry (s16 x y z pad, twice): the caller's s3, saved by the test.
     * The game ignores its heights and takes the doorway as endlessly high; with
     * the camera pitched such a column always reaches into the view. */
    const uint32_t box = psx_mod_read_word(cpu->gpr[29] + 0x7Cu);
    int behind = 1, off_left = 1, off_right = 1;
    if (box < 0x80010000u || box >= 0x80200000u || (box & 1u)) return 0;
    for (uint32_t i = 0; i < 8u; i++) {
        const int64_t x = (int16_t)psx_mod_read_half(box + ((i & 1u) ? 8u : 0u)) + ((i & 1u) ? BBOX_SPARE : -BBOX_SPARE);
        const int64_t y = (int16_t)psx_mod_read_half(box + ((i & 2u) ? 10u : 2u)) + ((i & 2u) ? BBOX_SPARE : -BBOX_SPARE);
        const int64_t z = (int16_t)psx_mod_read_half(box + ((i & 4u) ? 12u : 4u)) + ((i & 4u) ? BBOX_SPARE : -BBOX_SPARE);
        const int64_t vx = (((int64_t)(int32_t)c[5] << 12) + r11 * x + r12 * y + r13 * z) >> 12;
        const int64_t vz = (((int64_t)(int32_t)c[7] << 12) + r31 * x + r32 * y + r33 * z) >> 12;
        if (vz > 0) behind = 0;
        if (vx * h + left * vz > 0) off_left = 0;
        if (vx * h + right * vz < 0) off_right = 0;
    }
    return behind || off_left || off_right;
}

static void bbox_left_widen(struct CPUState* cpu, uint32_t address) {
    static int outside;
    const int32_t m = psx_mod_widescreen_x_margin();
    if (m <= 0) return;
    if (address == BBOX_LEFT_SITES[0][0]) {    /* always the first test of a box */
        outside = bbox_outside_view(cpu, m);
        psx_mod_counter_add(outside ? "widescreen.doorway_out" : "widescreen.doorway_in", 1);
    }
    /* X <= 0 at all eight tests makes the game drop the box. */
    cpu->gpr[2] = outside ? 0u : (uint32_t)((int32_t)cpu->gpr[2] + m);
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

/* Under water the picture is tinted by one see-through diamond per draw buffer:
 * top (128,-240), bottom (128,480), left and right corners at x -128 and 384
 * that sway up and down. That just covers 256 pixels; in the wide picture its
 * slanted edges left the outer screen corners untinted and black. The frame-end
 * VSync call comes after the diamond is built and before the frame is drawn:
 * move the two corners out in proportion. The checks also make it a one-time
 * change for a packet that is not rebuilt. */
static void widescreen_water(struct CPUState* cpu, uint32_t address) {
    static const uint32_t packets[2] = {0x80037700u, 0x80037724u};
    int32_t out = 2 * psx_mod_widescreen_x_margin();
    (void)address;
    if (out <= 0 || cpu->gpr[31] != 0x800868C4u) return;    /* the frame-end call */
    if (out > 250) out = 250;                               /* the GPU drops anything 1024 wide */
    for (int i = 0; i < 2; i++) {
        const uint32_t p = packets[i];
        if ((psx_mod_read_word(p + 4u) >> 24) != 0x3Au || psx_mod_read_word(p + 8u) != 0xFF100080u ||
            psx_mod_read_word(p + 0x20u) != 0x01E00080u || psx_mod_read_half(p + 0x10u) != 0xFF80u ||
            psx_mod_read_half(p + 0x18u) != 0x0180u) continue;
        psx_mod_write_half(p + 0x10u, (uint16_t)(-128 - out));
        psx_mod_write_half(p + 0x18u, (uint16_t)(384 + out));
        psx_mod_counter_add("widescreen.water", 1);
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
    (void)psx_mod_register_instruction_plugin("tenka.widescreen.water", 0x80034A88u,
                                              0x3C028003u, widescreen_water);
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
static int32_t g_obj_ms;             /* game time since the objects last ran */

static void fps60_dt(struct CPUState* cpu, uint32_t address) {
    /* v0 = HBlank count; the game computes (v0 + 15) >> 4. */
    const uint32_t t = (cpu->gpr[2] & 0xFFFFu) + g_dt_rem;
    (void)address;
    g_dt_rem = t & 15u;
    cpu->gpr[2] = (t & ~15u) - 15u;
    g_tick_acc += (int32_t)(t >> 4);
    g_obj_ms += (int32_t)(t >> 4);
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

/* Every object but the player (enemies, pickups, doors, lifts) runs on the
 * 30 Hz tick. 0x80087830 walks the object list 0x800565F0[1..127] (1 is the
 * player) and calls each object's update function (+0xB4), skipping objects
 * that have none: on other frames the loaded pointer reads as none. Their code
 * mixes per-frame counts with the frame time, so on a tick they see the time
 * since their last run (about 33 ms), and the real one is put back after the
 * loop. The +0xB8 message calls (damage, triggers) still run every frame. */
#define OBJ_UPDATE_TEST    0x8008791Cu
#define OBJ_UPDATE_TEST_W  0x10400003u   /* beqz v0, 0x8008792C */
#define OBJ_UPDATE_END     0x80087948u
#define OBJ_UPDATE_END_W   0x0C01A1A4u   /* jal 0x80068690 */

static int g_obj_dt_set;
static uint16_t g_obj_dt_real;

static void fps60_object(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (psx_mod_read_word(DEMO_MODE) != 0u) return;
    if (cpu->gpr[17] == psx_mod_read_word(PLAYER_PTR)) return;
    if (!g_tick) {
        cpu->gpr[2] = 0u;
        return;
    }
    if (!g_obj_dt_set) {
        int32_t ms = g_obj_ms > 100 ? 100 : g_obj_ms;
        g_obj_dt_real = psx_mod_read_half(DT_ADDR);
        if (ms > (int32_t)g_obj_dt_real) psx_mod_write_half(DT_ADDR, (uint16_t)ms);
        g_obj_dt_set = 1;
    }
}
static void fps60_objects_end(struct CPUState* cpu, uint32_t address) {
    (void)cpu; (void)address;
    if (g_obj_dt_set) psx_mod_write_half(DT_ADDR, g_obj_dt_real);
    g_obj_dt_set = 0;
    if (g_tick) g_obj_ms = 0;
}

/* Counters that step by a constant once per drawn frame. On frames between
 * two logic ticks the constant is taken off first, so the add changes nothing:
 * walk phase, weapon sway, a 5-frame blink, the target box countdown, the
 * rapid-fire and charge counters, look-up/down keys, two weapon glow levels. */
static const uint32_t HOLD_SITES[][2] = {
    {0x800A05B8u, 0x24420001u}, {0x800B1C90u, 0x24420001u}, {0x800AC0CCu, 0x24420001u},
    {0x8008F480u, 0x2442FFFFu}, {0x800B1170u, 0x2442FFFFu}, {0x800B1308u, 0x24420001u},
    {0x800A0A00u, 0x2442FFF8u}, {0x800A0A40u, 0x24420008u},
    {0x800B0994u, 0x24420020u}, {0x800B0998u, 0x24630020u},
};
static void fps60_hold(struct CPUState* cpu, uint32_t address) {
    const uint32_t op = psx_mod_read_word(address);      /* addiu rX, rX, imm */
    if (!g_tick) cpu->gpr[(op >> 21) & 31u] -= (uint32_t)(int32_t)(int16_t)op;
}
/* The same for the weapon glow while it rises. Its adds share a branch delay
 * slot, so the two stores (sb v0 / sb v1) are hooked: +0x20 is taken off. */
#define GLOW_A           0x800B08CCu
#define GLOW_A_W         0xA022B5D8u
#define GLOW_B           0x800B08DCu
#define GLOW_B_W         0xA023B5E0u
static void fps60_glow(struct CPUState* cpu, uint32_t address) {
    if (!g_tick) cpu->gpr[address == GLOW_A ? 2 : 3] -= 0x20u;
}

/* View bob and footsteps: the stride phase 0x80063584 grows by the walking
 * speed once per frame, standing (0x800A14C4) and crouched (0x800A179C).
 * Turning adds the turn speed (+0xDA) to the yaw once per frame
 * (0x800A1140). All are scaled by dt/33, so they stay smooth at 60 fps. */
#define STRIDE_A         0x800A14C4u
#define STRIDE_B         0x800A179Cu
#define STRIDE_W         0x00621821u   /* addu v1, v1, v0 */
#define TURN_ADD         0x800A1140u
#define TURN_ADD_W       0x00431021u   /* addu v0, v0, v1 */
static int32_t g_stride_rem, g_turn_rem;

static int32_t scale_dt(int32_t v, int32_t* rem) {
    const int32_t n = v * fps60_dt_ms() + *rem;
    *rem = n % 33;
    return n / 33;
}
static void fps60_stride(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (psx_mod_read_word(DEMO_MODE) != 0u) return;
    cpu->gpr[2] = (uint32_t)scale_dt((int32_t)cpu->gpr[2], &g_stride_rem);
}
static void fps60_turn(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (psx_mod_read_word(DEMO_MODE) != 0u) return;
    if ((int16_t)cpu->gpr[3] == 0) g_turn_rem = 0;
    cpu->gpr[3] = (uint32_t)scale_dt((int16_t)cpu->gpr[3], &g_turn_rem);
}

/* Weapon model animation (recoil, moving parts): one routine per weapon,
 * called every frame by 0x800B2EC0, plus a spin (0x800B7068). They only move
 * model parts by fixed steps, so they are left out between ticks. */
static const uint32_t WEAPON_ANIM_FNS[] = {
    0x800B3BFCu, 0x800B3F8Cu, 0x800B44B4u, 0x800B4AA4u, 0x800B4E98u,
    0x800B533Cu, 0x800B587Cu, 0x800B5D4Cu, 0x800B7068u,
};
static int fps60_weapon_anim(struct CPUState* cpu, uint32_t address) {
    (void)cpu; (void)address;
    return !g_tick;                   /* 1: handled, nothing to do */
}

/* Walking backwards: forward pushes are scaled by the frame time, the three
 * backward ones (run, walk, crouch) are a constant per frame, tuned for 33 ms.
 * v1 holds the push when it is added to the z speed (one site per case) and
 * taken from the x speed (shared). Scaled by dt/33 like the rest. */
#define BACK_Z_W         0x962200D4u   /* lhu v0, 0xD4(s1) */
#define BACK_X           0x800A09C0u
#define BACK_X_W         0x00431023u   /* subu v0, v0, v1 */
static const uint32_t BACK_Z_SITES[] = { 0x800A08CCu, 0x800A0938u, 0x800A098Cu };
static int32_t g_back_z_rem, g_back_x_rem;
static void fps60_back(struct CPUState* cpu, uint32_t address) {
    if (psx_mod_read_word(DEMO_MODE) != 0u) return;
    cpu->gpr[3] = (uint32_t)scale_dt((int32_t)cpu->gpr[3],
                                     address == BACK_X ? &g_back_x_rem : &g_back_z_rem);
}

/* Room lights and animated screens: 0x80078CF4 calls each visible room's
 * routines once per frame. They step a fade or a picture number, then write
 * colours or texture coordinates into the room model's GPU packets. There are
 * two sets of packets, used in turn, and only the one being built is written.
 * Between ticks the step must not run, but this frame's set still needs the
 * result of the last one: the colours and texture words are copied over from
 * the other set, and the call goes to an empty game routine. */
#define LIGHTS_A         0x80079148u
#define LIGHTS_B         0x80079224u
#define LIGHTS_W         0x3C028005u   /* lui v0, 0x8005 (v1 = routine) */
#define EMPTY_FN         0x80011FB4u
#define MODEL_TABLE      0x800559B4u   /* 44 bytes each: +2 count, +0x28 list */
#define PACKET_SETS      0x800595B8u   /* +0x24, +0x28: the two sets */
#define DRAW_SET_PTR     0x80066204u   /* -> index (0, 1) of the set being built */

static int guest_ram(uint32_t a, uint32_t size) {
    return !(a & 3u) && a >= 0x80010000u && a < 0x80200000u && size <= 0x80200000u - a;
}
static void copy_model_look(uint32_t model) {
    uint32_t sets, cur, src, dst, list, count, i;
    if (!guest_ram(model, 44u)) return;
    sets = psx_mod_read_word(PACKET_SETS);
    cur = psx_mod_read_word(DRAW_SET_PTR);
    if (!guest_ram(sets, 0x2Cu)) return;
    if (!guest_ram(cur, 4u) && ((cur & 3u) || cur < 0x1F800000u || cur > 0x1F8003FCu))
        return;                                            /* it is in the scratchpad */
    cur = psx_mod_read_word(cur);
    if (cur > 1u) return;
    dst = psx_mod_read_word(sets + 0x24u + 4u * cur);
    src = psx_mod_read_word(sets + 0x24u + 4u * (cur ^ 1u));
    list = psx_mod_read_word(model + 0x28u);
    count = psx_mod_read_half(model + 2u);
    if (!guest_ram(list, count * 12u)) return;
    for (i = 0; i < count; i++) {
        const uint32_t off = psx_mod_read_word(list + 12u * i) << 2;
        const uint32_t s = src + off, d = dst + off;
        uint32_t code, w = 1u, v, corners;
        if (!guest_ram(s, 52u) || !guest_ram(d, 52u)) continue;
        code = psx_mod_read_word(s + 4u) >> 24;
        if ((code & 0xE0u) != 0x20u ||                     /* polygons only */
            ((code ^ (psx_mod_read_word(d + 4u) >> 24)) & 0xFCu)) continue;
        corners = (code & 8u) ? 4u : 3u;
        for (v = 0; v < corners; v++) {
            if (v == 0u || (code & 0x10u)) {               /* colour */
                psx_mod_write_word(d + 4u * w, psx_mod_read_word(s + 4u * w));
                w++;
            }
            w++;                                           /* position: kept */
            if (code & 4u) {                               /* texture */
                psx_mod_write_word(d + 4u * w, psx_mod_read_word(s + 4u * w));
                w++;
            }
        }
    }
}
static void fps60_lights(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (!g_tick && cpu->gpr[3] != 0u && psx_mod_read_word(EMPTY_FN) == 0x03E00008u &&
        psx_mod_read_word(EMPTY_FN + 4u) == 0u) {
        copy_model_look(psx_mod_read_word(MODEL_TABLE) + 4u * cpu->gpr[4]);  /* a0 = 11 n */
        cpu->gpr[3] = EMPTY_FN;
    }
}

/* Sparks, flashes, debris (object types from 1000): 0x8009D7C4 moves, fades
 * and draws one effect per call, all in one routine and by fixed steps. Their
 * life time is counted in the object update, already on the tick. Between
 * ticks the effect is drawn as usual, and its data (*(obj+4), a block of the
 * game's allocator, size in the word before it) is put back before its next
 * step. It cannot be put back at once: the block also holds the GPU packets
 * just queued. Nothing is put back if the block changed in the meantime. */
#define EFFECT_FN        0x8009D7C4u
#define EFFECT_FN_W      0x27BDFFE8u   /* addiu sp, sp, -0x18 */
#define EFFECT_END       0x8009D8F0u
#define EFFECT_END_W     0x8FBF0010u   /* lw ra, 0x10(sp) */
#define FRAME_COUNT      0x8006419Cu
#define FX_SLOTS         64
#define FX_MAX_WORDS     8192u
typedef struct {
    uint32_t obj, data, words, frame, cap;
    uint32_t* before;
    uint32_t* after;
} FxSave;
static FxSave g_fx[FX_SLOTS];
static FxSave* g_fx_open;

static void fps60_effect(struct CPUState* cpu, uint32_t address) {
    const uint32_t obj = cpu->gpr[4], frame = psx_mod_read_word(FRAME_COUNT);
    uint32_t data, words, i;
    FxSave *f = NULL, *spare = NULL;
    (void)address;
    g_fx_open = NULL;
    if (psx_mod_read_word(DEMO_MODE) != 0u) return;
    data = psx_mod_read_word(obj + 4u);
    if (data < 0x80010000u || data >= 0x80200000u || (data & 3u)) return;
    words = (psx_mod_read_word(data - 4u) & 0x00FFFFFCu) >> 2;
    if (words == 0u || words > FX_MAX_WORDS || data + words * 4u > 0x80200000u) return;
    for (i = 0; i < FX_SLOTS; i++) {
        FxSave* e = &g_fx[i];
        if (e->obj == obj) { f = e; break; }
        /* An effect not drawn in the previous frame is over or out of view. */
        if (!spare && (e->obj == 0u || frame - e->frame > 1u)) spare = e;
    }
    if (f) {
        if (f->frame == frame) return;            /* drawn twice in one frame */
        if (f->frame + 1u == frame && f->data == data && f->words == words) {
            for (i = 0; i < words && psx_mod_read_word(data + i * 4u) == f->after[i]; i++) {}
            if (i == words) {
                for (i = 0; i < words; i++)
                    if (f->before[i] != f->after[i])
                        psx_mod_write_word(data + i * 4u, f->before[i]);
                psx_mod_counter_add("fps60.fx_back", 1);
            } else {
                psx_mod_counter_add("fps60.fx_changed", 1);
            }
        }
        f->obj = 0u;
    } else {
        f = spare;
    }
    if (g_tick) return;
    if (!f) { psx_mod_counter_add("fps60.fx_full", 1); return; }
    if (f->cap < words) {
        uint32_t* b = (uint32_t*)realloc(f->before, words * 4u);
        uint32_t* a;
        if (!b) return;
        f->before = b;
        a = (uint32_t*)realloc(f->after, words * 4u);
        if (!a) return;
        f->after = a;
        f->cap = words;
    }
    for (i = 0; i < words; i++) f->before[i] = psx_mod_read_word(data + i * 4u);
    f->obj = obj; f->data = data; f->words = words; f->frame = frame;
    g_fx_open = f;
}
static void fps60_effect_end(struct CPUState* cpu, uint32_t address) {
    uint32_t i;
    (void)cpu; (void)address;
    if (!g_fx_open) return;
    for (i = 0; i < g_fx_open->words; i++)
        g_fx_open->after[i] = psx_mod_read_word(g_fx_open->data + i * 4u);
    g_fx_open = NULL;
}

static void fps60_activate(void) {
    int i;
    for (i = 0; i < FX_SLOTS; i++) g_fx[i].obj = 0u;
    g_fx_open = NULL;
    g_stride_rem = g_turn_rem = g_back_z_rem = g_back_x_rem = 0;
    for (i = 0; i < (int)(sizeof WEAPON_ANIM_FNS / sizeof WEAPON_ANIM_FNS[0]); i++)
        (void)psx_mod_set_function_replacement(WEAPON_ANIM_FNS[i], fps60_weapon_anim);
    g_obj_ms = 0;
    g_obj_dt_set = 0;
    g_dt_rem = 0;
    g_tick_acc = 0;
    g_tick = 1;
    g_grav_rem = 0;
    g_weapon_skipped = 0;
    g_gate_open = 0;
    psx_mod_set_guest_cycle_scale_gate(0);   /* opened by the first gameplay frame */
}

PSX_MOD_CONSTRUCTOR(register_tenka_fps60) {
    for (int i = 0; i < (int)(sizeof HOLD_SITES / sizeof HOLD_SITES[0]); i++)
        (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", HOLD_SITES[i][0],
                                                  HOLD_SITES[i][1], fps60_hold);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", GLOW_A,
                                              GLOW_A_W, fps60_glow);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", GLOW_B,
                                              GLOW_B_W, fps60_glow);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", STRIDE_A,
                                              STRIDE_W, fps60_stride);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", STRIDE_B,
                                              STRIDE_W, fps60_stride);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", TURN_ADD,
                                              TURN_ADD_W, fps60_turn);
    for (int i = 0; i < 3; i++)
        (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", BACK_Z_SITES[i],
                                                  BACK_Z_W, fps60_back);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", BACK_X,
                                              BACK_X_W, fps60_back);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", LIGHTS_A,
                                              LIGHTS_W, fps60_lights);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", LIGHTS_B,
                                              LIGHTS_W, fps60_lights);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", EFFECT_FN,
                                              EFFECT_FN_W, fps60_effect);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", EFFECT_END,
                                              EFFECT_END_W, fps60_effect_end);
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
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", OBJ_UPDATE_TEST,
                                              OBJ_UPDATE_TEST_W, fps60_object);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.logic", OBJ_UPDATE_END,
                                              OBJ_UPDATE_END_W, fps60_objects_end);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.dt", DT_ROUND_A,
                                              DT_ROUND_W, fps60_dt);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.dt", DT_ROUND_B,
                                              DT_ROUND_W, fps60_dt);
}

/* ------------------------------------------------------------------ */
/* CPU boost: a steady 30 fps in busy rooms. The game waits for two VBlanks
 * per frame; when a frame's code needs longer than that on a 33.87 MHz CPU it
 * drops to 20 fps. This charges each instruction 100/N of its guest time, so
 * the emulated CPU runs at N% speed. VBlank, timers, sound and disc keep
 * hardware rate, and the frame wait stays at two VBlanks: never above 30.
 *
 * The clock fraction is set here instead of through [timing]
 * guest_cycle_scale, for two reasons. That one takes whole multiples only,
 * and 2x costs the host far more than the 1.5x that is enough. It also puts
 * its gate into save states, which once switched an overclock back on with
 * the option off. Nothing here is saved.
 *
 * It applies only between gameplay frames: the CD driver hangs at boot with
 * a faster clock, and other library waits count loop spins too. Any other
 * VSync wait ends it, and so do BOOST_IDLE_VBLANKS without a gameplay frame
 * (loading). */
#define BOOST_IDLE_VBLANKS 12u

extern uint32_t g_psx_gcs_recip_q16;   /* psx_cycles.h: 65536 = normal speed */
extern uint32_t g_psx_gcs_frac;

static uint32_t g_boost_percent = 100u;
static uint32_t g_boost_idle;
static int g_boost_on;

static void boost_set(int on) {
    uint32_t recip;
    if (g_boost_percent <= 100u) on = 0;
    recip = on ? 6553600u / g_boost_percent : 65536u;
    if (g_boost_on == on && g_psx_gcs_recip_q16 == recip) return;
    g_boost_on = on;
    g_psx_gcs_recip_q16 = recip;
    g_psx_gcs_frac = 0u;
    psx_mod_counter_add(on ? "boost.on" : "boost.off", 1);
}

static void boost_vsync(struct CPUState* cpu, uint32_t address) {
    (void)address;
    /* 0 instead of 2: the 60 fps option rewrote this frame's wait. */
    if (cpu->gpr[31] == VSYNC_RA_FRAME && (cpu->gpr[4] == 2u || cpu->gpr[4] == 0u) &&
        psx_mod_read_word(DEMO_MODE) == 0u) {
        g_boost_idle = 0u;
        boost_set(1);
    } else if ((int32_t)cpu->gpr[4] >= 0) {   /* VSync(-1) only reads the counter */
        boost_set(0);
    }
}

/* VSync gives up after a number of loop spins: allow more on a faster CPU. */
static void boost_vwait(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if (g_boost_on) cpu->gpr[5] *= (g_boost_percent + 99u) / 100u;
}

static void boost_vblank(void) {
    if (g_boost_on && ++g_boost_idle > BOOST_IDLE_VBLANKS) boost_set(0);
}

static void boost_activate(void) {
    char buf[16] = "";
    uint32_t percent = 0u;
    const char* c = buf;
    psx_mod_current_option_value("speed", buf, sizeof buf);
    for (; *c >= '0' && *c <= '9'; c++) percent = percent * 10u + (uint32_t)(*c - '0');
    if (percent < 100u || percent > 400u) percent = 150u;
    g_boost_percent = percent;
    g_boost_idle = 0u;
    g_boost_on = 0;
    g_psx_gcs_recip_q16 = 65536u;
    g_psx_gcs_frac = 0u;
}

PSX_MOD_CONSTRUCTOR(register_tenka_boost) {
    (void)psx_mod_register_activation_plugin("tenka.boost", boost_activate);
    (void)psx_mod_register_vblank_plugin("tenka.boost.watch", boost_vblank);
    (void)psx_mod_register_instruction_plugin("tenka.boost.vsync", VSYNC_FN,
                                              VSYNC_FN_W, boost_vsync);
    (void)psx_mod_register_instruction_plugin("tenka.boost.vsync", VWAIT_FN,
                                              VWAIT_FN_W, boost_vwait);
}

/* The 60 fps option brings its own boost: a frame then has one VBlank instead
 * of two. 400 and not 300: the wait-loop skip (game.toml idle_skip) needs the
 * same cycle count on every pass, which 300 does not give. It wins over the
 * 30 fps option when both are on. */
#define FPS60_BOOST_PERCENT 400u

static void fps60_boost_activate(void) {
    boost_activate();
    g_boost_percent = FPS60_BOOST_PERCENT;
}
static void fps60_boost_vsync(struct CPUState* cpu, uint32_t address) {
    g_boost_percent = FPS60_BOOST_PERCENT;
    boost_vsync(cpu, address);
}

PSX_MOD_CONSTRUCTOR(register_tenka_fps60_boost) {
    (void)psx_mod_register_activation_plugin("tenka.fps60.boost", fps60_boost_activate);
    (void)psx_mod_register_vblank_plugin("tenka.fps60.boost.watch", boost_vblank);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.boost.vsync", VSYNC_FN,
                                              VSYNC_FN_W, fps60_boost_vsync);
    (void)psx_mod_register_instruction_plugin("tenka.fps60.boost.vsync", VWAIT_FN,
                                              VWAIT_FN_W, boost_vwait);
}

/* ------------------------------------------------------------------ */
/* Enemy attack sound. The spiked enemy swings in 18 steps, one per game
 * frame, and its sound starts when its decision code finds the swing at step
 * 10 with the player in reach. That code runs every 50 ms: on each frame when
 * the game runs at 20 fps, but only on every other one at a steady 30, so it
 * sees either the even or the odd steps, and whole fights stay silent. It
 * calls 0x800A1958 right before the test (s0 = enemy). When step 10 was
 * missed there, the swing is set from 11 back to 10: the sound plays and the
 * swing takes one step more, which also puts the next one in line. The enemy
 * code sits at a different place in each level, so it is recognised by the
 * two instructions after the call. */
#define REACH_FN         0x800A1958u
#define REACH_FN_W       0x27BDFFC0u   /* addiu sp, sp, -0x40 */
#define REACH_NEXT_1     0x86030084u   /* lh v1, 0x84(s0) */
#define REACH_NEXT_2     0x3402000Au   /* ori v0, zero, 10 */
#define SWING_STEP       0x84u
static struct { uint32_t obj; int step; } g_swing[16];
static unsigned g_swing_next;

static void attack_sound(struct CPUState* cpu, uint32_t address) {
    const uint32_t ra = cpu->gpr[31], obj = cpu->gpr[16];
    int step, i;
    (void)address;
    if ((ra & 3u) || ra < 0x80010000u || ra > 0x801FFFF8u ||
        (obj & 3u) || obj < 0x80010000u || obj > 0x801FFF00u) return;
    if (psx_mod_read_word(ra) != REACH_NEXT_1 ||
        psx_mod_read_word(ra + 4u) != REACH_NEXT_2) return;
    step = (int16_t)psx_mod_read_half(obj + SWING_STEP);
    for (i = 0; i < 16 && g_swing[i].obj != obj; i++) {}
    if (i == 16) {
        i = (int)(g_swing_next++ & 15u);
        g_swing[i].obj = obj;
    } else if (step == 11 && g_swing[i].step == 9) {
        step = 10;
        psx_mod_write_half(obj + SWING_STEP, 10u);
        psx_mod_counter_add("attacksound.fixed", 1);
    }
    g_swing[i].step = step;
}

PSX_MOD_CONSTRUCTOR(register_tenka_attack_sound) {
    (void)psx_mod_register_instruction_plugin("tenka.attacksound", REACH_FN,
                                              REACH_FN_W, attack_sound);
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

/* ---- Missing walls and floors ----
 * The level renderer cuts large or near polygons into pieces, mostly to hide
 * the PS1's texture warping. The pieces live in fixed arrays (per frame 750 of
 * the usual gouraud textured kind); once 726 are used, every further polygon
 * that asks to be cut is skipped, which leaves black holes, typically in the
 * room behind a door. When an array is 60 % full, polygons that projected
 * cleanly and fit the GPU's size limit are drawn whole instead: same list, same
 * order, and perspective correction keeps the texture straight. Polygons that
 * reach behind the camera are still cut.
 * Loop A (0x8007A6B4) draws whole when depth v0 > s5, loop B (0x8007AC70) when
 * area a0 <= v0; both have just projected the corners into the packet at s0.
 * Loop A's cuts visibly bend the texture of slanted walls (TLC B, room 66: the
 * lit wall beyond the corridor), so its polygons are always drawn whole. The
 * pieces' corners are rounded, so next to a wall that is cut (it reaches behind
 * the camera) a whole one alone leaves a thin crack along the shared edge. While
 * there is space the wall is therefore linked whole AND cut: the pieces are
 * linked later, so they are drawn first, underneath, and fill the crack.
 * Loop B draws whole only when space runs out. */
#define WALLS_A_W      0x02A2102Au   /* slt v0, s5, v0 */
#define WALLS_B_W      0x0044102Au   /* slt v0, v0, a0 */

static int walls_can_draw_whole(uint32_t packet, uint32_t flag) {
    const uint32_t code = psx_mod_read_byte(packet + 7u);
    const uint32_t stride = 4u + ((code & 4u) ? 4u : 0u) + ((code & 0x10u) ? 4u : 0u);
    const uint32_t corners = (code & 8u) ? 4u : 3u;
    int x0 = 32767, x1 = -32768, y0 = 32767, y1 = -32768;
    if (flag & 0x80000000u) return 0;   /* a corner is behind or beside the usable range */
    for (uint32_t i = 0; i < corners; i++) {
        const int x = (int16_t)psx_mod_read_half(packet + 8u + i * stride);
        const int y = (int16_t)psx_mod_read_half(packet + 10u + i * stride);
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    return x1 - x0 <= 1023 && y1 - y0 <= 511;
}

static int walls_space_low(void) {
    return psx_mod_read_word(0x80063ECCu) >= 440u || psx_mod_read_word(0x8005D554u) >= 137u ||
           psx_mod_read_word(0x80063EC8u) >= 46u || psx_mod_read_word(0x8005D550u) >= 16u;
}

/* What the game does at 0x8007ABB8: AddPrim into the level's draw list. */
static void walls_link(uint32_t packet) {
    const uint32_t buffer = psx_mod_read_word(psx_mod_read_word(0x80066204u));
    const uint32_t list = psx_mod_read_word(0x80051870u + 4u * buffer);
    const uint32_t head = psx_mod_read_word(list);
    psx_mod_write_word(packet, (psx_mod_read_word(packet) & 0xFF000000u) | (head & 0x00FFFFFFu));
    psx_mod_write_word(list, (head & 0xFF000000u) | (packet & 0x00FFFFFFu));
}

static void walls_loop_a(struct CPUState* cpu, uint32_t address) {
    const uint32_t packet = cpu->gpr[16];
    (void)address;
    if ((int32_t)cpu->gpr[21] < (int32_t)cpu->gpr[2]) return;
    if (!walls_can_draw_whole(packet, psx_mod_read_word(cpu->gpr[29] + 0x2Cu))) return;
    psx_mod_counter_add("walls.whole_a", 1);
    if (walls_space_low() || (psx_mod_read_byte(packet + 7u) & 2u)) {
        cpu->gpr[2] = 0x7FFFFFFFu;   /* whole only; see-through walls would blend twice */
        return;
    }
    walls_link(packet);              /* and let the game cut it too */
    psx_mod_counter_add("walls.sealed_a", 1);
}

static void walls_loop_b(struct CPUState* cpu, uint32_t address) {
    (void)address;
    if ((int32_t)cpu->gpr[4] <= (int32_t)cpu->gpr[2] || !walls_space_low()) return;
    if (!walls_can_draw_whole(cpu->gpr[16], psx_mod_read_word(cpu->gpr[29] + 0x38u))) return;
    cpu->gpr[2] = 0x7FFFFFFFu;
    psx_mod_counter_add("walls.whole_b", 1);
}

/* Rooms missing from the visibility lists. Every room has a hand-made list of
 * the rooms that can be seen from it (48-byte records at *0x80052124: count at
 * +4, list at +0x2C; entries: s16 room, s16 steps, s16, s16 boxes, then 16
 * bytes per box). Some lists lack a room at the end of a long corridor, which
 * shows as a black hole until the player walks one room further. Before the
 * renderer (0x80078CF4) walks the list of the player's room, hand it a copy in
 * free memory with the rooms its direct neighbours can see added. The game's
 * own test of the boxes against the screen still drops what is not in view. */
#define ROOMS_SITE     0x80079094u
#define ROOMS_SITE_W   0xA7B60CD8u   /* sh s6, 0xCD8(sp): count in s6, list in s3 */
#define ROOMS_TABLE    0x80052124u
#define ROOMS_COPY     0x801F9000u   /* unused by the game, see LS_BASE */
#define ROOMS_COPY_END 0x801FA000u
#define ROOMS_MAX      40            /* the renderer's arrays hold 50 */

static int rooms_ram(uint32_t a) { return a >= 0x80010000u && a < 0x801F8000u && !(a & 1u); }

static uint32_t rooms_copy_entry(uint32_t to, uint32_t from, uint32_t steps, uint32_t boxes) {
    for (uint32_t i = 0; i < 8u + 16u * boxes; i += 2u)
        psx_mod_write_half(to + i, i == 2u ? (uint16_t)steps : psx_mod_read_half(from + i));
    return to + 8u + 16u * boxes;
}

static void rooms_extend(struct CPUState* cpu, uint32_t address) {
    const uint32_t table = psx_mod_read_word(ROOMS_TABLE), list = cpu->gpr[19];
    const uint32_t own = (uint16_t)cpu->gpr[22];
    const uint32_t here = psx_mod_read_word(cpu->gpr[29] + 0xA28u);   /* the player's room */
    uint16_t have[ROOMS_MAX + 1];
    uint32_t n = 0, to = ROOMS_COPY, at = list;
    (void)address;
    if (own == 0u || own > ROOMS_MAX || !rooms_ram(table) || !rooms_ram(list)) return;
    for (uint32_t i = 0; i < own; i++) {
        const uint32_t boxes = psx_mod_read_half(at + 6u);
        if (boxes > 16u || to + 8u + 16u * boxes > ROOMS_COPY_END) return;
        have[n++] = psx_mod_read_half(at);
        to = rooms_copy_entry(to, at, psx_mod_read_half(at + 2u), boxes);
        at += 8u + 16u * boxes;
    }
    at = list;
    for (uint32_t i = 0; i < own; i++) {
        const uint32_t next = table + 48u * psx_mod_read_half(at);
        if (psx_mod_read_half(at + 2u) == 1u) {
            const uint32_t count = psx_mod_read_half(next + 4u);
            uint32_t e = psx_mod_read_word(next + 0x2Cu);
            for (uint32_t j = 0; j < count && count <= ROOMS_MAX && rooms_ram(e); j++) {
                const uint16_t room = psx_mod_read_half(e);
                const uint32_t boxes = psx_mod_read_half(e + 6u);
                uint32_t k = 0;
                if (boxes > 16u) break;
                while (k < n && have[k] != room) k++;
                if (k == n && room != here && n < ROOMS_MAX && to + 8u + 16u * boxes <= ROOMS_COPY_END) {
                    have[n++] = room;
                    to = rooms_copy_entry(to, e, psx_mod_read_half(e + 2u) + 1u, boxes);
                }
                e += 8u + 16u * boxes;
            }
        }
        at += 8u + 16u * psx_mod_read_half(at + 6u);
    }
    if (n == own) return;
    cpu->gpr[19] = ROOMS_COPY;
    cpu->gpr[22] = n;
    psx_mod_counter_add("rooms.added", n - own);
}

PSX_MOD_CONSTRUCTOR(register_tenka_walls) {
    static const uint32_t a[] = {0x8007A7E8u, 0x8007A864u, 0x8007A8E0u, 0x8007A95Cu, 0x8007A9F0u, 0x8007AA84u, 0x8007AB18u, 0x8007ABACu};
    static const uint32_t b[] = {0x8007ADDCu, 0x8007AE90u, 0x8007AF44u, 0x8007AFF8u, 0x8007B0C4u, 0x8007B190u, 0x8007B25Cu, 0x8007B328u};
    (void)psx_mod_register_instruction_plugin("tenka.walls", ROOMS_SITE, ROOMS_SITE_W, rooms_extend);
    for (unsigned i = 0; i < 8u; i++) {
        (void)psx_mod_register_instruction_plugin("tenka.walls", a[i], WALLS_A_W, walls_loop_a);
        (void)psx_mod_register_instruction_plugin("tenka.walls", b[i], WALLS_B_W, walls_loop_b);
    }
}

/* Default keyboard and mouse map for player 1 (documented in README.md, keep
 * the two in sync). Used for a new keybinds.ini and by a reset. */
void psx_title_keyboard_defaults(PsxPlayerBinds *k, PsxPlayerBinds *alt)
{
    const PsxPlayerBinds none = {0};
    *k = none;
    k->up       = SDL_SCANCODE_W;         alt->up     = SDL_SCANCODE_UP;
    k->down     = SDL_SCANCODE_S;         alt->down   = SDL_SCANCODE_DOWN;
    k->l3       = SDL_SCANCODE_A;         alt->l3     = SDL_SCANCODE_LEFT;  /* strafe left  */
    k->r3       = SDL_SCANCODE_D;         alt->r3     = SDL_SCANCODE_RIGHT; /* strafe right */
    k->cross    = PSXKB_MOUSE_SC(1);      alt->cross  = SDL_SCANCODE_E;     /* fire */
    k->triangle = SDL_SCANCODE_SPACE;     alt->triangle = SDL_SCANCODE_ESCAPE; /* jump; back in menus */
    k->circle   = SDL_SCANCODE_LCTRL;     alt->circle = SDL_SCANCODE_C;     /* crouch */
    k->square   = SDL_SCANCODE_LSHIFT;    /* run */
    k->r1       = PSXKB_MOUSE_SC(3);      alt->r1     = SDL_SCANCODE_Q;     /* HUD, item panel */
    k->l1       = SDL_SCANCODE_PAGEUP;    /* look up   */
    k->l2       = SDL_SCANCODE_PAGEDOWN;  /* look down */
    k->start    = SDL_SCANCODE_RETURN;
    k->select   = SDL_SCANCODE_TAB;
}

/* The 0.1.1 map: as above without Escape and the Left / Right arrows. */
int psx_title_keyboard_superseded(const PsxPlayerBinds *k, const PsxPlayerBinds *alt)
{
    const PsxPlayerBinds none = {0};
    PsxPlayerBinds now, old;
    psx_title_keyboard_defaults(&now, (old = none, &old));
    old.triangle = old.l3 = old.r3 = SDL_SCANCODE_UNKNOWN;
    return memcmp(k, &now, sizeof now) == 0 &&
           (memcmp(alt, &old, sizeof old) == 0 || memcmp(alt, &none, sizeof none) == 0);
}
