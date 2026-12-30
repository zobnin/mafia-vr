#pragma once
#include <stdint.h>
#include <strings.h>

extern int quest_width, quest_height;

int quest_boot(int argc, char **argv);
int quest_start(void);
void quest_present(int movie);
void quest_movie_target(void);
int quest_stereo(void);
const float *quest_sprite_camera(void);
unsigned quest_read_asset(void *buf, unsigned limit, const char *name);
unsigned quest_program(const char *vs, const char *fs, const char *name);
int quest_view_matrices(float m[2][16], const float *projection, int inset);
int quest_view_uniforms(int matrix, int mode, const float *projection, int inset);
uint32_t quest_hud_flags(void);
int quest_dashboard(void);
const float *quest_select_wheel(const char *family, uint32_t node);
int quest_fade_uniforms(int matrix, const void *vertices, unsigned width, unsigned height);
uint32_t quest_flare_count(void);
int quest_flare_uniforms(int matrix, const void *vertices, const float projection[16],
                         unsigned width, unsigned height);
int fam_in_game(void);
int fam_cutscene_playing(void);
uint32_t fam_find_frame(const char *name);
int quest_newspaper_shot(void);
int quest_hide_newspaper_draw(const float world[16], int screen);
typedef struct {
    float rect[4];
    unsigned font;
    const char *text;
    float panel_left, panel_right;
} MenuFocus;
int fam_menu_focus(MenuFocus *focus);
enum TouchMode { TOUCH_MENU, TOUCH_FOOT, TOUCH_CAR, TOUCH_CUTSCENE, TOUCH_GUNNER };
enum { WALK_VIEW = 1, SCOPE_VIEW = 5, DOOR_VIEW = 7, CHASE_VIEW = 8, WAGON_VIEW = 17 };

static inline int airport_mission(const char *mission) {
    return mission && !strcasecmp(mission, "mise16-letiste");
}

// Game 1.2 attaches the gunner to the truck with seat -1 (0x572214)
// and selects camera 23 (0x57234c). The camera has no driving target.
// At the airport Paulie takes seat 0. The normal passenger handler
// (0x593a76 -> 0x592b70) also reads fire and reload from the foot layout.
static inline enum TouchMode player_controls(uint32_t vehicle, uint32_t seat,
                                             uint32_t cameraMode, uint32_t drivingTarget,
                                             const char *mission) {
    // 0x5ed1e0 attaches camera 17 to the wagon. The player still uses
    // the walking handler (0x593a13) and the usual action key (0x593f10).
    if (!vehicle || (cameraMode == WAGON_VIEW && !drivingTarget)) return TOUCH_FOOT;
    if (seat == UINT32_MAX && cameraMode == 23 && !drivingTarget) return TOUCH_GUNNER;
    if (seat >= 1 && seat <= 3 && drivingTarget == vehicle && cameraMode == CHASE_VIEW &&
        airport_mission(mission)) return TOUCH_GUNNER;
    return TOUCH_CAR;
}
enum TouchMode fam_touch_mode(void);
// Match the stock exterior camera's look direction at 0x591c7d.
enum { GLANCE_REAR = 2 };
static inline int car_glance(int left, int right) {
    return left && right ? GLANCE_REAR : !!right - !!left;
}
int fam_car_glance(void);
int fam_analog_walk(void);
int quest_character_view(void);
int quest_first_person(void);
int quest_block_fire(void);
float quest_glass_opacity(const float world[16]);
int quest_steering_matrix(const float world[16]);
int quest_draw_wheel(const void *vertices, unsigned stride, unsigned count,
                     const void *indices, unsigned n, const float worldView[16],
                     const float view[16], const float projection[16], unsigned program, int cull);
uint32_t quest_held_model(void);
uint32_t quest_body_visual(void);
typedef struct { float steer, gas, brake, x, y; } QuestAxes;
QuestAxes quest_axes(void);
