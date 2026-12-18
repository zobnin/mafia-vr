#include <assert.h>
#include <stdio.h>
#include "../native/display.h"

static void check_outline(float row, const char *text, float top, float bottom, float pitch) {
    const MenuFocus focus={{.25f,.2f,.2f,row/600.f},text ? 1u : 0u,text};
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

static void check_profile(const char *model, int w, int h) {
    QuestDisplay d={.rates={72,80,90,120},.rate_count=4,.default_rate=1};
    display_sizes(&d,model,(EyeSize){1680,1760},(EyeSize){4096,4096});
    assert(d.count==4 && d.sizes[0].width==w && d.sizes[0].height==h);
    display_restore(&d,0,0,0);
    assert(d.selected==0 && d.rate==1 && d.crosshair);
    d.crosshair=0;
    display_restore(&d,0,0,0);
    assert(d.crosshair);
    display_restore(&d,1440,1440,119.99f);
    assert(d.selected==2 && d.rate==3);
    display_restore(&d,9999,1920,90);
    assert(d.selected==0 && d.rate==2);
    display_restore(&d,1680,1760,NAN);
    assert(d.selected==1 && d.rate==1);
}

int main(void) {
    // Visible text bounds in 800 x 600 menu units from Quest 3 captures.
    check_outline(30,"Load Game",4.7f,23.f,25);
    check_outline(30,"Options",4.8f,24.9f,25);
    check_outline(25,"High",4.f,20.8f,23);
    check_outline(23,"2064 x 2208",3.9f,17.8f,23);
    check_outline(16,NULL,0,16,20); // Slider
    check_profile("Quest 2",1832,1920);
    check_profile("Quest 3",2064,2208);
    check_profile("Quest 3S",1832,1920);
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
