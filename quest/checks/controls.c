// Host-side checks for Touch input over multiple OpenXR frames.
#include <assert.h>
#include <stdio.h>
#include "../native/touch.h"

#define KEY(name) (1u << SDL_CONTROLLER_BUTTON_##name)

TouchLayout layouts[LAYOUT_COUNT]={DEFAULT_LAYOUT,DEFAULT_LAYOUT};
TouchCapture capture_button;
static TouchState state;
static FadeSkip skip;
static int fading;
static float axes[SDL_CONTROLLER_AXIS_MAX];
static int switched, camera, flat;
static int scoped, zoom;
static int captured;

void layout_finish(int key) {
    captured=key;
    capture_button.state=CAPTURE_IDLE;
}

static void analog_tests(void) {
    TouchState car = {.mode=TOUCH_CAR}, fast = car;
    float a[SDL_CONTROLLER_AXIS_MAX] = {0};
    a[SDL_CONTROLLER_AXIS_LEFTX]=.5f;
    a[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]=.5f;
    a[SDL_CONTROLLER_AXIS_TRIGGERLEFT]=1;
    touch_analog(&car,a,.02f);
    assert(car.steer>0 && car.steer<.25f && car.gas>0 && car.gas<.4f);
    assert(car.brake>car.gas && car.brake<1);
    touch_analog(&fast,a,.01f);
    touch_analog(&fast,a,.01f);
    assert(fabsf(car.steer-fast.steer)<.00001f && fabsf(car.brake-fast.brake)<.00001f);
    for(int i=0;i<60;i++) touch_analog(&car,a,.01f);
    assert(car.gas>.47f && car.gas<.50f && car.steer>.25f && car.steer<.35f && car.brake==1);
    a[SDL_CONTROLLER_AXIS_LEFTX]=-1;
    a[SDL_CONTROLLER_AXIS_TRIGGERLEFT]=0;
    for(int i=0;i<60;i++) touch_analog(&car,a,.01f);
    assert(car.steer==-1 && car.brake==0);
    int b[SDL_CONTROLLER_BUTTON_MAX] = {0};
    touch_transition(&car,b,a,TOUCH_FOOT);
    assert(car.gas==0 && car.steer==0);
    a[0]=.6f; a[1]=-.8f;
    for(int i=0;i<60;i++) touch_analog(&car,a,.01f);
    assert(fabsf(car.walk_x-.6f)<.00001f && fabsf(car.walk_y+.8f)<.00001f);
}

static Uint32 frame(enum TouchMode mode, Uint32 ms, Uint32 keys, float x, float y, float rt) {
    int b[SDL_CONTROLLER_BUTTON_MAX] = {0};
    for (int i = 0; i <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT; ++i) b[i] = (keys >> i) & 1;
    axes[SDL_CONTROLLER_AXIS_RIGHTX] = x;
    axes[SDL_CONTROLLER_AXIS_RIGHTY] = y;
    axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = 0;
    axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = rt;
    touch_transition(&state, b, axes, mode);
    if (capture_button.state) touch_capture(&state,b,axes);
    touch_fade(&skip, &state, b, fading, ms);
    int character = (mode == TOUCH_FOOT || mode == TOUCH_GUNNER) && !flat;
    enum TouchClick click = touch_clicks(&state, b, axes, ms, character);
    touch_modifier(&state, b, axes, ms, character, scoped ? &zoom : NULL);
    switched += click == CLICK_SCREEN;
    camera += click == CLICK_VIEW;
    Uint32 result = 0;
    for (int i = 0; i <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT; ++i) if (b[i]) result |= 1u << i;
    return result;
}

static void layout_tests(void) {
    TouchLayout *foot=&layouts[LAYOUT_FOOT], *car=&layouts[LAYOUT_CAR];
    assert(layout_parse(foot,"1023456789"));
    assert(!layout_parse(foot,"0123456788"));
    assert(!layout_parse(foot,"012345678"));
    assert(!layout_parse(foot,"012345678x"));
    assert(frame(TOUCH_FOOT,19000,KEY(A),0,0,0)==KEY(B));
    assert(frame(TOUCH_FOOT,19010,KEY(B),0,0,0)==KEY(X));
    assert(frame(TOUCH_CAR,19020,KEY(A),0,0,0)==KEY(X));
    assert(frame(TOUCH_CAR,19030,KEY(B),0,0,0)==KEY(B));
    assert(frame(TOUCH_CUTSCENE,19040,KEY(A),0,0,0)==KEY(A));
    assert(!frame(TOUCH_MENU,19050,0,0,0,0));
    assert(frame(TOUCH_MENU,19060,KEY(A),0,0,0)==KEY(A));
    *foot=(TouchLayout)DEFAULT_LAYOUT;
    assert(frame(TOUCH_FOOT,19070,KEY(B),0,0,0)==KEY(B));

    // The map modifier and the short/long view gesture follow their new
    // buttons. Only the two physical stick clicks can switch screens.
    int views=camera, screens=switched;
    layout_assign(foot,TK_X,TK_R3);
    assert(frame(TOUCH_FOOT,19100,KEY(RIGHTSTICK),0,-1,0)==KEY(DPAD_UP));
    assert(!frame(TOUCH_FOOT,19110,0,0,0,0));
    assert(!frame(TOUCH_FOOT,19120,KEY(X),0,0,0));
    assert(!frame(TOUCH_FOOT,19150,0,0,0,0) && camera==views+1);
    assert(!frame(TOUCH_FOOT,19200,KEY(X),0,0,0));
    assert(frame(TOUCH_FOOT,19550,KEY(X),0,0,0)==KEY(RIGHTSTICK));
    frame(TOUCH_FOOT,19560,0,0,0,0);
    assert(!frame(TOUCH_FOOT,19570,KEY(RIGHTSTICK),0,0,0));
    assert(!frame(TOUCH_FOOT,19580,KEY(RIGHTSTICK)|KEY(LEFTSTICK),0,0,0));
    assert(!frame(TOUCH_FOOT,19590,0,0,0,0));
    assert(camera==views+1 && switched==screens+1);

    layout_assign(foot,TK_RT,TK_RG);
    assert(!frame(TOUCH_FOOT,19591,KEY(RIGHTSTICK),0,0,0));
    assert(frame(TOUCH_FOOT,19592,KEY(RIGHTSTICK),0,0,1)==KEY(RIGHTSHOULDER));
    assert(!frame(TOUCH_FOOT,19593,0,0,0,0));

    assert(frame(TOUCH_GUNNER,19600,0,0,0,.75f)==KEY(RIGHTSHOULDER));
    assert(!axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    assert(!frame(TOUCH_GUNNER,19610,KEY(RIGHTSHOULDER),0,0,0));
    assert(axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]==1);
    layout_assign(car,TK_RT,TK_LT);
    assert(!frame(TOUCH_CAR,19620,0,0,0,.64f));
    assert(!axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] && axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT]==.64f);

    // Release the selecting A first. Ignore chords, cancel with Menu,
    // and never pass a captured B or right trigger back to navigation.
    capture_button.state=CAPTURE_RELEASE;
    assert(!frame(TOUCH_MENU,19700,KEY(A),0,0,0));
    assert(capture_button.state==CAPTURE_RELEASE);
    assert(!frame(TOUCH_MENU,19710,0,0,0,0));
    assert(capture_button.state==CAPTURE_READY);
    assert(!frame(TOUCH_MENU,19720,KEY(B)|KEY(Y),0,0,0));
    assert(!frame(TOUCH_MENU,19730,KEY(Y),0,0,0));
    assert(capture_button.state==CAPTURE_RELEASE);
    assert(!frame(TOUCH_MENU,19740,0,0,0,0));
    assert(!frame(TOUCH_MENU,19750,KEY(B),0,0,0) && captured==TK_B);
    assert(!frame(TOUCH_MENU,19760,KEY(B),0,0,0));
    capture_button.state=CAPTURE_READY;
    assert(!frame(TOUCH_MENU,19770,0,0,0,.8f) && captured==TK_RT);
    assert(!axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    frame(TOUCH_MENU,19780,0,0,0,.8f);
    assert(!axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    capture_button.state=CAPTURE_READY;
    assert(!frame(TOUCH_MENU,19790,KEY(START),0,0,0) && captured==-1);
    assert(!frame(TOUCH_MENU,19800,KEY(START),0,0,0));
}

static void gunner_tests(void) {
    const enum TouchMode gunner = player_controls(42, UINT32_MAX, 23, 0, NULL);
    assert(gunner == TOUCH_GUNNER);
    assert(player_controls(0, UINT32_MAX, 23, 0, NULL) == TOUCH_FOOT);
    assert(player_controls(42, 0, 23, 0, NULL) == TOUCH_CAR);
    assert(player_controls(42, UINT32_MAX, 8, 42, NULL) == TOUCH_CAR);
    assert(player_controls(42, UINT32_MAX, 23, 42, NULL) == TOUCH_CAR);
    assert(player_controls(42, 0, WAGON_VIEW, 0, "mise19-mesto") == TOUCH_FOOT);
    assert(player_controls(42, UINT32_MAX, WAGON_VIEW, 0, NULL) == TOUCH_FOOT);
    assert(player_controls(42, 0, WAGON_VIEW, 42, NULL) == TOUCH_CAR);

    const char *airport = "mise16-letiste";
    assert(player_controls(42, 0, CHASE_VIEW, 42, airport) == TOUCH_CAR);
    assert(player_controls(42, 1, DOOR_VIEW, 42, airport) == TOUCH_CAR);
    assert(player_controls(42, 1, CHASE_VIEW, 43, airport) == TOUCH_CAR);
    assert(player_controls(42, 1, CHASE_VIEW, 42, "mise15-mesto") == TOUCH_CAR);
    assert(player_controls(42, 1, CHASE_VIEW, 42, airport) == TOUCH_GUNNER);
    assert(player_controls(42, 3, CHASE_VIEW, 42, airport) == TOUCH_GUNNER);

    // A held accelerator must not fire on the switch to the truck bed.
    flat = 0;
    frame(TOUCH_CAR,18000,0,0,0,1);
    assert(!frame(gunner,18010,0,0,0,1) && !axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    frame(gunner,18020,0,0,0,0);
    assert(!frame(gunner,18030,0,.2f,-1,1));
    assert(axes[SDL_CONTROLLER_AXIS_RIGHTX]==.2f && axes[SDL_CONTROLLER_AXIS_RIGHTY]==-1);
    assert(axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]==1);
    touch_analog(&state,axes,.02f);
    assert(!state.gas && !state.brake && !state.steer);
    assert(frame(gunner,18040,KEY(B),0,0,0)==KEY(B));
    int before = camera;
    for (int i=0;i<2;i++) {
        assert(!frame(gunner,18100+i*200,KEY(RIGHTSTICK),0,0,0));
        assert(!frame(gunner,18200+i*200,0,0,0,0));
        assert(camera == before+i+1);
    }
    assert(!frame(gunner,18500,KEY(RIGHTSTICK),0,0,0));
    assert(!frame(TOUCH_CUTSCENE,18550,0,0,0,1));
    assert(camera == before+2 && !axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
}

int main(void) {
    analog_tests();
    // A menu click and a held B cannot carry into play.
    assert(frame(TOUCH_MENU, 0, KEY(A), 1, 0, 0) == KEY(A));
    assert(axes[SDL_CONTROLLER_AXIS_RIGHTX] == 1);
    assert(frame(TOUCH_MENU, 10, KEY(B), 0, 0, 1) == KEY(B));
    assert(!frame(TOUCH_CAR, 20, KEY(B), 0, 0, 1));
    assert(axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] == 0);
    assert(!frame(TOUCH_CAR, 30, 0, 0, 0, 0));
    assert(frame(TOUCH_CAR, 40, KEY(B), 0, 0, 1) == KEY(B));
    assert(axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] == 1);
    Uint32 grips=KEY(LEFTSHOULDER)|KEY(RIGHTSHOULDER);
    assert(frame(TOUCH_CAR, 41, KEY(B)|grips, 0, 0, 1)==(KEY(B)|grips));
    assert(frame(TOUCH_CAR, 42, KEY(B)|grips, 0, 0, 1)==(KEY(B)|grips));
    assert(frame(TOUCH_CAR, 43, KEY(B)|KEY(RIGHTSHOULDER), 0, 0, 1)==(KEY(B)|KEY(RIGHTSHOULDER)));
    assert(frame(TOUCH_CAR, 44, KEY(B), 0, 0, 1)==KEY(B));
    assert(!frame(TOUCH_FOOT, 50, KEY(B), 0, 0, 1));
    assert(axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] == 0);

    // Both fists are free. Either release order of X + right grip
    // must end crouching without toggling the map.
    for (int first=0;first<2;++first) {
        Uint32 x=KEY(X), rg=KEY(RIGHTSHOULDER);
        assert(!frame(TOUCH_FOOT,50,grips,0,0,0));
        assert(!frame(TOUCH_FOOT,50,first ? rg : x,0,0,0));
        assert(frame(TOUCH_FOOT,50,x|grips,0,0,0)==rg);
        assert(!frame(TOUCH_FOOT,50,first ? x : rg,0,0,0));
        assert(!frame(TOUCH_FOOT,50,0,0,0,0) && !state.map_open);
    }
    flat=1;
    assert(frame(TOUCH_FOOT,50,grips,0,0,0)==grips);
    flat=0;
    // The same physical button opens and closes the map in both modes.
    for (int car=0; car<=1; ++car) {
        enum TouchMode mode = car ? TOUCH_CAR : TOUCH_FOOT;
        Uint32 t = 51 + car*5;
        assert(!frame(mode, t, KEY(X), 0, 0, 0));
        assert(frame(mode, t+1, 0, 0, 0, 0) == KEY(BACK));
        assert(frame(mode, t+2, 0, 0, 0, 0) == KEY(BACK));
        assert(frame(mode, t+3, KEY(X), 0, 0, 0) == KEY(BACK));
        assert(!frame(mode, t+4, 0, 0, 0, 0));
    }
    // The virtual X stays independent in either release order.
    assert(frame(TOUCH_FOOT, 60, KEY(A)|KEY(X), 0, 0, 0) == KEY(X));
    assert(frame(TOUCH_FOOT, 70, KEY(A), 0, 0, 0) == KEY(X));
    assert(!frame(TOUCH_FOOT, 80, 0, 0, 0, 0));
    assert(frame(TOUCH_CAR, 90, KEY(A)|KEY(X), 0, 0, 0) == KEY(X));
    assert(!frame(TOUCH_CAR, 100, KEY(X), 0, 0, 0));
    assert(frame(TOUCH_CAR, 110, KEY(A), 0, 0, 0) == KEY(X));
    assert(frame(TOUCH_CAR, 120, KEY(X)|KEY(A), 0, 0, 0) == KEY(X));
    assert(!frame(TOUCH_CAR, 130, 0, 0, 0, 0));

    // A sends the original jump/climb action on the virtual pad.
    assert(frame(TOUCH_FOOT, 131, KEY(A), 0, 0, 0) == KEY(X));
    assert(frame(TOUCH_FOOT, 132, KEY(A), 0, 0, 0) == KEY(X));
    assert(!frame(TOUCH_FOOT, 133, 0, 0, 0, 0));
    // A held climb cannot apply the brake. Holding X through an exit
    // must not toggle the map when released on foot.
    assert(frame(TOUCH_FOOT, 134, KEY(A), 0, 0, 0) == KEY(X));
    assert(!frame(TOUCH_CAR, 135, KEY(A), 0, 0, 0));
    assert(!frame(TOUCH_CAR, 136, 0, 0, 0, 0));
    assert(!frame(TOUCH_CAR, 137, KEY(X), 0, 0, 0));
    assert(!frame(TOUCH_FOOT, 138, KEY(X), 0, 0, 0));
    assert(!frame(TOUCH_FOOT, 139, 0, 0, 0, 0));

    // Diagonal movements select one direction, with no residual look.
    assert(frame(TOUCH_FOOT, 140, KEY(X), -.7f, .71f, 0) == KEY(DPAD_DOWN));
    assert(frame(TOUCH_FOOT, 150, KEY(X), -.8f, .6f, 0) == KEY(DPAD_DOWN));
    assert(!frame(TOUCH_FOOT, 160, 0, -1, 0, 0));
    assert(!axes[SDL_CONTROLLER_AXIS_RIGHTX] && !axes[SDL_CONTROLLER_AXIS_RIGHTY]);
    assert(!frame(TOUCH_FOOT, 170, 0, 0, 0, 0));
    assert(!frame(TOUCH_FOOT, 180, 0, -1, 0, 0));
    assert(axes[SDL_CONTROLLER_AXIS_RIGHTX] == -1);

    // Stagger both clicks and releases. A solo tap or horn still works.
    assert(!frame(TOUCH_CAR, 200, KEY(LEFTSTICK), 0, 0, 0));
    assert(!frame(TOUCH_CAR, 245, KEY(LEFTSTICK)|KEY(RIGHTSTICK), 0, 0, 0));
    assert(!frame(TOUCH_CAR, 345, KEY(LEFTSTICK)|KEY(RIGHTSTICK), 0, 0, 0));
    assert(!frame(TOUCH_CAR, 400, KEY(RIGHTSTICK), 0, 0, 0));
    assert(!frame(TOUCH_CAR, 450, 0, 0, 0, 0));
    assert(!frame(TOUCH_CAR, 500, KEY(RIGHTSTICK), 0, 0, 0));
    assert(frame(TOUCH_CAR, 540, 0, 0, 0, 0) == KEY(RIGHTSTICK));
    assert(!frame(TOUCH_CAR, 600, KEY(LEFTSTICK), 0, 0, 0));
    assert(frame(TOUCH_CAR, 700, KEY(LEFTSTICK), 0, 0, 0) == KEY(LEFTSTICK));
    assert(switched == 1);
    frame(TOUCH_FOOT, 720, 0, 0, 0, 0);
    for(int i=0;i<80;i++) {
        frame(TOUCH_FOOT,730+i,0,.9f,0,0);
        assert(touch_snap(&state,axes,1)==(i==0));
        assert(!axes[2] && !axes[3]);
    }
    frame(TOUCH_FOOT,820,0,-.9f,0,0);
    assert(!touch_snap(&state,axes,1));
    assert(!frame(TOUCH_FOOT,825,KEY(X),-.9f,0,0));
    assert(!touch_snap(&state,axes,1));
    frame(TOUCH_FOOT,830,0,.1f,0,0);
    assert(!touch_snap(&state,axes,1));
    frame(TOUCH_FOOT,840,0,-.9f,0,0);
    assert(touch_snap(&state,axes,1)==-1);
    frame(TOUCH_FOOT,850,0,0,0,0);
    assert(!touch_snap(&state,axes,1));
    assert(!frame(TOUCH_FOOT,860,KEY(X),1,0,0));
    assert(!touch_snap(&state,axes,1));
    frame(TOUCH_FOOT,870,0,1,0,0);
    assert(!touch_snap(&state,axes,1));

    // Holding A to climb must not skip the next cutscene.
    assert(frame(TOUCH_FOOT,880,KEY(A),0,0,0)==KEY(X));
    assert(!frame(TOUCH_CUTSCENE,890,KEY(A),0,0,0));
    assert(!frame(TOUCH_CUTSCENE,900,0,0,0,0));
    assert(!frame(TOUCH_CUTSCENE,910,KEY(RIGHTSTICK),0,0,0));
    assert(!frame(TOUCH_CUTSCENE,920,0,0,0,0));
    // Only the skip key gets through, even with a gameplay chord.
    assert(frame(TOUCH_CUTSCENE,930,KEY(A)|KEY(X),1,0,1)==KEY(A));
    assert(!axes[SDL_CONTROLLER_AXIS_RIGHTX] && !axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    assert(!frame(TOUCH_CAR,940,KEY(A)|KEY(X),1,0,1));
    assert(!axes[SDL_CONTROLLER_AXIS_RIGHTX] && !axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    assert(!frame(TOUCH_CAR,950,0,0,0,0));
    assert(!frame(TOUCH_CAR,960,KEY(X),0,0,0));
    assert(!frame(TOUCH_CAR,1600,0,0,0,0));
    assert(!frame(TOUCH_CAR,1700,KEY(X),0,0,1));
    assert(frame(TOUCH_CAR,1810,0,0,0,1)==KEY(BACK));
    assert(frame(TOUCH_CAR,2600,0,0,0,1)==KEY(BACK));
    assert(!frame(TOUCH_MENU,2650,0,0,0,0));
    assert(!frame(TOUCH_CAR,2700,0,0,0,0));
    // A tap on the mission title reaches the first skippable frame only.
    fading = 1;
    assert(!frame(TOUCH_FOOT,2800,KEY(A),0,0,0));
    assert(!frame(TOUCH_FOOT,2900,0,0,0,0));
    assert(frame(TOUCH_CUTSCENE,9400,0,0,0,0)==KEY(A));
    assert(!frame(TOUCH_CUTSCENE,9420,0,0,0,0));
    assert(!frame(TOUCH_CAR,9500,KEY(A),0,0,0));
    assert(frame(TOUCH_CUTSCENE,9530,KEY(A),0,0,0)==KEY(A));
    assert(!frame(TOUCH_CUTSCENE,9550,KEY(A),0,0,0));
    assert(!frame(TOUCH_CAR,9600,0,0,0,0));
    assert(!frame(TOUCH_CAR,9700,KEY(A),0,0,0));
    fading = 0;
    assert(!frame(TOUCH_CAR,9800,0,0,0,0));
    assert(!frame(TOUCH_CUTSCENE,9950,0,0,0,0));
    assert(frame(TOUCH_FOOT,10000,KEY(A),0,0,0)==KEY(X));
    fading = 1;
    assert(!frame(TOUCH_FOOT,10014,0,0,0,0));
    assert(frame(TOUCH_CUTSCENE,16000,0,0,0,0)==KEY(A));
    assert(!frame(TOUCH_CUTSCENE,16014,0,0,0,0));
    fading = 0;

    // Select once per vertical flick, even if held, rolled or reversed.
    assert(!frame(TOUCH_FOOT,16100,0,0,.5f,0));
    assert(!axes[3]);
    assert(frame(TOUCH_FOOT,16120,0,.71f,-.8f,0)==KEY(DPAD_RIGHT));
    assert(!axes[2] && !axes[3] && !touch_snap(&state,axes,1));
    assert(!frame(TOUCH_FOOT,16140,0,0,-1,0));
    assert(!frame(TOUCH_FOOT,16160,0,1,0,0));
    assert(!touch_snap(&state,axes,1));
    assert(!frame(TOUCH_FOOT,16180,0,0,1,0));
    assert(!frame(TOUCH_FOOT,16200,0,0,0,0));
    assert(frame(TOUCH_FOOT,16220,0,0,1,0)==KEY(DPAD_LEFT));
    assert(!frame(TOUCH_FOOT,16240,KEY(X),0,1,0));
    assert(!frame(TOUCH_FOOT,16260,0,0,0,0));
    assert(frame(TOUCH_FOOT,16280,KEY(X),0,-1,0)==KEY(DPAD_UP));
    assert(!frame(TOUCH_FOOT,16300,0,0,-1,0));
    assert(!frame(TOUCH_FOOT,16320,0,0,0,0));
    assert(!frame(TOUCH_FOOT,16340,0,.8f,-.71f,0));
    assert(touch_snap(&state,axes,1)==1);
    assert(!frame(TOUCH_FOOT,16360,0,0,-1,0));

    // One zoom step per flick, including at the limits. A held flick
    // cannot turn into a weapon change when leaving the scope.
    scoped=1;
    zoom=4;
    assert(!frame(TOUCH_FOOT,16361,0,0,-1,0) && zoom==4);
    int steps[]={8,8,4,2,2,4};
    for (int i=0; i<6; ++i) {
        float y=i<2 || i==5 ? -1 : 1;
        assert(!frame(TOUCH_FOOT,16362+3*i,0,0,0,0));
        assert(!frame(TOUCH_FOOT,16363+3*i,0,.5f,y,0));
        assert(!frame(TOUCH_FOOT,16364+3*i,0,0,y,0));
        assert(zoom==steps[i] && !axes[2] && !axes[3]);
    }
    scoped=0;
    assert(!frame(TOUCH_FOOT,16381,0,0,-1,0));
    assert(!frame(TOUCH_FOOT,16382,0,0,0,0));
    assert(frame(TOUCH_FOOT,16383,0,0,-1,0)==KEY(DPAD_RIGHT));
    scoped=1;
    assert(!frame(TOUCH_FOOT,16384,0,0,0,0));
    assert(frame(TOUCH_FOOT,16385,KEY(X),0,-1,0)==KEY(DPAD_UP) && zoom==4);
    assert(!frame(TOUCH_FOOT,16386,0,0,0,0));
    scoped=0;

    // R3 tap changes view. Holding it or using both sticks must never do so.
    assert(!camera);
    assert(!frame(TOUCH_FOOT,16400,KEY(RIGHTSTICK),0,0,0));
    assert(!frame(TOUCH_FOOT,16500,KEY(RIGHTSTICK),0,0,0));
    assert(!frame(TOUCH_FOOT,16600,0,0,0,0));
    assert(camera==1);
    assert(!frame(TOUCH_FOOT,16700,KEY(RIGHTSTICK),0,0,0));
    assert(frame(TOUCH_FOOT,17050,KEY(RIGHTSTICK),0,0,0)==KEY(RIGHTSTICK));
    assert(frame(TOUCH_FOOT,17200,0,0,0,0)==KEY(RIGHTSTICK));
    assert(!frame(TOUCH_FOOT,17230,KEY(RIGHTSTICK),0,0,0));
    assert(!frame(TOUCH_FOOT,17260,KEY(RIGHTSTICK)|KEY(LEFTSTICK),0,0,0));
    assert(!frame(TOUCH_FOOT,17300,0,0,0,0));
    assert(camera==1 && switched==2);
    assert(!frame(TOUCH_FOOT,17400,KEY(RIGHTSTICK),0,0,0));
    assert(!frame(TOUCH_CAR,17430,0,0,0,0));
    assert(camera==1);
    // A holds the handbrake. Only X with the right stick shifts gears.
    assert(frame(TOUCH_CAR,17440,KEY(A),1,0,0)==KEY(X));
    assert(frame(TOUCH_CAR,17445,KEY(A),0,0,0)==KEY(X));
    assert(!frame(TOUCH_CAR,17450,0,0,0,0));
    assert(frame(TOUCH_CAR,17460,KEY(X),1,0,0)==KEY(DPAD_RIGHT));
    assert(!frame(TOUCH_CAR,17465,0,0,0,0));
    assert(frame(TOUCH_CAR,17470,KEY(X),-1,0,0)==KEY(DPAD_LEFT));
    assert(!frame(TOUCH_CAR,17475,0,0,0,0));
    assert(frame(TOUCH_CAR,17480,KEY(X),0,1,0)==KEY(DPAD_DOWN));
    assert(!frame(TOUCH_CAR,17490,0,0,0,0));
    flat = 1;
    assert(!frame(TOUCH_FOOT,17520,0,0,-1,0));
    assert(axes[3]==-1);
    assert(frame(TOUCH_FOOT,17550,KEY(X),-1,0,0)==KEY(DPAD_LEFT));
    assert(!frame(TOUCH_FOOT,17560,0,0,0,0));
    assert(frame(TOUCH_FOOT,17570,KEY(X),1,0,0)==KEY(DPAD_RIGHT));
    assert(!axes[SDL_CONTROLLER_AXIS_RIGHTX]);
    assert(!frame(TOUCH_FOOT,17580,0,0,0,0));
    // On the virtual screen A still jumps and leaves camera look available.
    assert(frame(TOUCH_FOOT,17590,KEY(A),1,0,0)==KEY(X));
    assert(axes[SDL_CONTROLLER_AXIS_RIGHTX]==1);
    assert(!frame(TOUCH_FOOT,17600,0,0,0,0));
    gunner_tests();
    layout_tests();
    puts("Touch controls passed");
}
