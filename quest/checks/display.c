#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "../native/display.h"

static char profile_dir[] = "/tmp/quest-display-XXXXXX";
const char *fam_user_dir(void) { return profile_dir; }

static void check_subtitle_config(void) {
    if (!mkdtemp(profile_dir)) abort();
    char path[sizeof profile_dir + sizeof "/quest-display.cfg"];
    snprintf(path,sizeof path,"%s/quest-display.cfg",profile_dir);
    display=(QuestDisplay){.rates={72,90},.rate_count=2};
    display_sizes(&display,"Quest 3",(EyeSize){1680,1760},(EyeSize){4096,4096});

    // Reload from a previous On state so a missing default cannot pass by accident.
    display.subtitles=1;
    display_load();
    assert(!display.subtitles && display.crosshair && display.snap_degrees==45);
    const char *legacy[]={
        "1440 1440 90 0 0\n",
        "resolution=1440x1440\nrefresh_hz=90\ncrosshair=off\nturn=smooth\n"
    };
    for (size_t i=0; i<sizeof legacy/sizeof legacy[0]; ++i) {
        FILE *f=fopen(path,"w");
        if (!f) abort();
        fputs(legacy[i],f);
        if (fclose(f)) abort();
        display.subtitles=1;
        display_load();
        assert(!display.subtitles && !display.crosshair && !display.snap_degrees);
        assert(display.selected==2 && display.rate==1);
    }

    display.subtitles=1;
    display_save();
    display_reset(&display);
    display_load();
    assert(display.subtitles && !display.crosshair && !display.snap_degrees);
    assert(display.selected==2 && display.rate==1);

    display_reset(&display);
    display_save();
    display.subtitles=1;
    display_load();
    assert(!display.subtitles && display.crosshair && display.snap_degrees==45);
    if (remove(path) || rmdir(profile_dir)) abort();
}

static void check_outline(float row, const char *text, float top, float bottom, float pitch) {
    const MenuFocus focus={{.25f,.2f,.2f,row/600.f},text ? 1u : 0u,text,0,1};
    float box[4];
    menu_outline(box,&focus);
    float y=(1-box[1])*300.f;
    float half=box[3]*300.f;
    float above=120.f+top-(y-half);
    float below=y+half-(120.f+bottom);
    // Allow half a menu pixel for the rasterized edges of the letters.
    assert(above>0 && below>0 && fabsf(above-below)<.5f);
    assert(2*half<=pitch+.001f);
    assert(fabsf(box[0]+.3f)<.0001f && fabsf(box[2]-.207f)<.0001f);
}

static void check_panel(float x, float width, float button, float size, float left, float right) {
    const MenuFocus focus={{button/800.f,.2f,size/800.f,.05f},1,"Options",x/800.f,(x+width)/800.f};
    float box[4];
    menu_outline(box,&focus);
    assert(fabsf((1+box[0]-box[2])*400.f-left)<.001f);
    assert(fabsf((1+box[0]+box[2])*400.f-right)<.001f);
}

static void check_profile(const char *model, int w, int h) {
    QuestDisplay d={.rates={72,80,90,120},.rate_count=4,.default_rate=1};
    display_sizes(&d,model,(EyeSize){1680,1760},(EyeSize){4096,4096});
    assert(d.count==4 && d.sizes[0].width==w && d.sizes[0].height==h);
    display_restore(&d,0,0,0);
    controls_restore(&d,1,-1); // No turn field in older profiles.
    assert(d.selected==0 && d.rate==1 && d.crosshair && d.snap_degrees==45);
    const int angles[]={15,30,45,60,90,0};
    for (int i=0; i<6; ++i) {
        controls_restore(&d,1,angles[i]);
        assert(d.snap_degrees==angles[i] && turn_index(d.snap_degrees)==i);
        assert(next_turn(d.snap_degrees)==angles[(i+1)%6]);
    }
    // Options -> VR resets both groups together.
    display_restore(&d,1440,1440,119.99f);
    d.lens_flare=1;
    d.subtitles=1;
    controls_restore(&d,0,0);
    assert(d.selected==2 && d.rate==3 && !d.crosshair && !d.snap_degrees);
    display_reset(&d);
    assert(d.selected==0 && d.rate==1 && !d.lens_flare && !d.subtitles);
    assert(d.crosshair && d.snap_degrees==45);
    controls_restore(&d,0,180);
    assert(!d.crosshair && d.snap_degrees==45);
    display_restore(&d,9999,1920,90);
    assert(d.selected==0 && d.rate==2);
    display_restore(&d,1680,1760,NAN);
    assert(d.selected==1 && d.rate==1);
}

int main(void) {
    // Visible text bounds in 800 x 600 menu units from Quest 3 captures.
    check_panel(40,217,50,200,48,249);       // Main menu
    check_panel(40,217,40,217,48,249);       // Options
    check_panel(55,217,55,217,63,264);       // Pause
    check_panel(125,550,142,66,139.2f,210.8f); // Player tab keeps its padding
    check_panel(170,460,395,200,392.2f,597.8f); // VR selector
    check_outline(30,"Load Game",4.7f,23.f,25);
    check_outline(30,"Options",4.8f,24.9f,25);
    check_outline(25,"High",4.f,20.8f,23);
    check_outline(25,"2064 x 2208",4.f,19.3f,25);
    check_outline(30,"VR",4.7f,23.f,30);
    check_outline(25,"Snap 45 deg",4.f,20.8f,30);
    check_outline(25,"Smooth",4.f,19.3f,30);
    check_outline(25,"Player",4.f,20.8f,25);
    check_outline(25,"Back",4.f,19.3f,25);
    check_outline(16,NULL,0,16,20); // Slider
    check_profile("Quest 2",1832,1920);
    check_profile("Quest 3",2064,2208);
    check_profile("Quest 3S",1832,1920);
    check_subtitle_config();
    QuestDisplay d={0};
    display_sizes(&d,"Quest 3",(EyeSize){1440,1440},(EyeSize){2048,2048});
    assert(d.count==2 && d.sizes[0].width==1440);
    assert(rate_index(&d,72)==-1);
    display_restore(&d,1280,1280,120);
    assert(d.selected==1 && d.rate==0);
    d=(QuestDisplay){0};
    display_sizes(&d,"unknown",(EyeSize){1700,1800},(EyeSize){2048,2048});
    assert(d.count==3 && d.sizes[0].height==1800);
    puts("Quest display profiles, fallbacks and menu outlines passed");
}
