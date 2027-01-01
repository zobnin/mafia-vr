#include <stdio.h>
#include <stdlib.h>
#include "display.h"
#include "layout.h"
#include "quest.h"
#include "win32hle.h"
#include "familia.h"

QuestDisplay display;
TouchLayout layouts[LAYOUT_COUNT]={DEFAULT_LAYOUT,DEFAULT_LAYOUT};
TouchCapture capture_button;

static void load_layouts(void) {
    char path[1024], line[64];
    snprintf(path,sizeof path,"%s/quest-controls.cfg",fam_user_dir());
    FILE *f=fopen(path,"r");
    if (!f) return;
    while (fgets(line,sizeof line,f)) {
        line[strcspn(line,"\r\n")]=0;
        if (!strncmp(line,"foot=",5)) layout_parse(&layouts[LAYOUT_FOOT],line+5);
        if (!strncmp(line,"car=",4)) layout_parse(&layouts[LAYOUT_CAR],line+4);
    }
    fclose(f);
}

static int save_layouts(void) {
    char path[1024], tmp[1032];
    snprintf(path,sizeof path,"%s/quest-controls.cfg",fam_user_dir());
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    FILE *f=fopen(tmp,"w");
    if (f) {
        for (int i=0; i<LAYOUT_COUNT; ++i) {
            fputs(i==LAYOUT_FOOT ? "foot=" : "car=",f);
            for (int j=0; j<TK_COUNT; ++j) fputc('0'+layouts[i].key[j],f);
            fputc('\n',f);
        }
        int ok=!ferror(f);
        if (fclose(f)==0 && ok && rename(tmp,path)==0) return 1;
        remove(tmp);
    }
    perror("[controls] save");
    return 0;
}

void display_load(void) {
    load_layouts();
    char path[1024];
    snprintf(path,sizeof path,"%s/quest-display.cfg",fam_user_dir());
    FILE *f = fopen(path,"r");
    int w=0,h=0,lens_flare=0,subtitles=0,crosshair=1,degrees=-1;
    float hz=0;
    if (f) {
        char line[128], extra;
        while (fgets(line,sizeof line,f)) {
            int x,y;
            float rate;
            line[strcspn(line,"\r\n")]=0;
            if (sscanf(line,"resolution=%5dx%5d %c",&x,&y,&extra)==2) w=x,h=y;
            else if (sscanf(line,"refresh_hz=%8f %c",&rate,&extra)==1) hz=rate;
            else if (!strcmp(line,"lens_flare=on")) lens_flare=1;
            else if (!strcmp(line,"lens_flare=off")) lens_flare=0;
            else if (!strcmp(line,"subtitles=on")) subtitles=1;
            else if (!strcmp(line,"subtitles=off")) subtitles=0;
            else if (!strcmp(line,"crosshair=on")) crosshair=1;
            else if (!strcmp(line,"crosshair=off")) crosshair=0;
            else if (!strcmp(line,"turn=smooth")) degrees=0;
            else if (sscanf(line,"turn=snap %8d %c",&x,&extra)==1 && x>0) degrees=x;
            // Previous builds wrote width, height, rate and optionally sight and angle.
            else if (sscanf(line,"%5d %5d %8f %8d %8d",&x,&y,&rate,&crosshair,&degrees)>=3) {
                w=x; h=y; hz=rate;
            }
        }
        fclose(f);
    }
    display_restore(&display,w,h,hz);
    display.lens_flare=lens_flare;
    display.subtitles=subtitles;
    controls_restore(&display,crosshair,degrees);
}

void display_save(void) {
    char path[1024], tmp[1032];
    snprintf(path,sizeof path,"%s/quest-display.cfg",fam_user_dir());
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    EyeSize s=display.sizes[display.selected];
    FILE *f=fopen(tmp,"w");
    if (f) {
        fprintf(f,"resolution=%dx%d\nrefresh_hz=%.2f\nlens_flare=%s\nsubtitles=%s\ncrosshair=%s\n",
                s.width,s.height,display.rates[display.rate],
                display.lens_flare ? "on" : "off",display.subtitles ? "on" : "off",
                display.crosshair ? "on" : "off");
        if (display.snap_degrees) fprintf(f,"turn=snap %d\n",display.snap_degrees);
        else fputs("turn=smooth\n",f);
        int ok=!ferror(f);
        if (fclose(f)==0 && ok && rename(tmp,path)==0) return;
        remove(tmp);
    }
    perror("[display] save");
}

// Game 1.2 menu records and widget IDs from optionsb.mnu and optionsa.mnu.
enum { CONTROLS=100, AUDIO_VIDEO=101, VR=102, OPTIONS_BACK=400,
       GAMMA_LABEL=75, GAMMA_SLIDER=80,
       RESET=90, BACK=91, RESOLUTION=113, REFRESH, LENS_FLARE, SUBTITLES, TURN, CROSSHAIR,
       VR_COUNT=CROSSHAIR-RESOLUTION+1,
       TAB=101, GUIDE=LAYOUT_COUNT, BINDING=300, GUIDE_TEXT=320,
       BUTTON_TAG=0x62757474, TEXT_TAG=0x73747874, SELECT_TAG=0x6273656c };
typedef struct {
    uint32_t id, type;
    float x,y,w,h;
    uint32_t text, flags;
} MenuRecord;
_Static_assert(sizeof(MenuRecord)==32,"MNU item");
typedef struct {
    MenuRecord record;
    char title[8], video[16], controls[16];
    char captions[VR_COUNT][32], values[VR_COUNT][32];
    char touch_title[48], tabs[3][24], actions[TK_COUNT][32], buttons[TK_COUNT][32], reset[24];
    char notes[5][80];
} Labels;
static Labels *labels;

void display_labels(void) {
    if (!labels) return;
    EyeSize s=display.sizes[display.selected];
    char (*values)[32]=labels->values;
    snprintf(values[0],sizeof values[0],"%d x %d",s.width,s.height);
    if (display.rate_count)
        snprintf(values[1],sizeof values[1],"%.0f Hz",display.rates[display.rate]);
    else strcpy(values[1],"System");
    strcpy(values[LENS_FLARE-RESOLUTION],display.lens_flare ? "On" : "Off");
    strcpy(values[SUBTITLES-RESOLUTION],display.subtitles ? "On" : "Off");
    char *turn=values[TURN-RESOLUTION];
    if (display.snap_degrees)
        snprintf(turn,sizeof values[0],"Snap %d deg",display.snap_degrees);
    else strcpy(turn,"Smooth");
    strcpy(values[CROSSHAIR-RESOLUTION],display.crosshair ? "On" : "Off");
}

static uint32_t item_by_id(uint32_t menu, unsigned id) {
    for (uint32_t it=MEM32(menu+0x14); it<MEM32(menu+0x18); it+=4) {
        uint32_t item=MEM32(it);
        if (item && MEM32(item+4)==id) return item;
    }
    return 0;
}

static void centre_button(uint32_t item, float x, float width) {
    MEM32(item+8)=(MEM32(item+8)&~0x40u)|0x80;
    MEMF(item+0x24)=x*MEMF(0x6bd888);
    MEMF(item+0x1c)=width*MEMF(0x6bd888);
}

static void show_row(uint32_t item, float y) {
    MEM32(item+8)|=0x30; // visible and enabled
    MEMF(item+0x28)=y*MEMF(0x6bd88c);
}

// The widget factory registers a child of the window. Reserve space in the
// menu's separate vector for input and destruction, as at 0x5ea4a5.
static int reserve_items(uint32_t menu, unsigned count) {
    if (MEM32(menu+0x18)+count*4<=MEM32(menu+0x1c)) return 1;
    uint32_t old=MEM32(menu+0x14), used=MEM32(menu+0x18)-old;
    uint32_t bytes=used+count*4, items=hle_call_guest(0x6106fc,1,&bytes);
    if (!items) return 0;
    memcpy(hle_ptr(items),hle_ptr(old),used);
    MEM32(menu+0x14)=items;
    MEM32(menu+0x18)=items+used;
    MEM32(menu+0x1c)=items+bytes;
    hle_call_guest(0x60fcf6,1,&old);
    return 1;
}

static uint32_t add_item(uint32_t menu, MenuRecord record, char *text) {
    uint32_t factory=MEM32(0x6bd8b0);
    while (factory && MEM32(factory+8)!=record.type) factory=MEM32(factory+12);
    if (!factory || !reserve_items(menu,1)) return 0;
    labels->record=record;
    uint32_t ecx=g_ecx, edx=g_edx;
    g_ecx=hle_va(&labels->record);
    g_edx=MEM32(menu+8);
    uint32_t item=hle_call_guest(MEM32(factory),0,NULL);
    g_ecx=ecx;
    g_edx=edx;
    if (!item) return 0;
    MEM32(MEM32(menu+0x18))=item;
    MEM32(menu+0x18)+=4;
    MEM32(item+0x10)=hle_va(text);
    return item;
}

static void menu_focus(uint32_t menu, uint32_t id) {
    uint32_t ecx=g_ecx;
    g_ecx=menu;
    hle_call_guest(0x5eb1c0,1,&id);
    g_ecx=ecx;
}

static void hide_items(uint32_t menu) {
    for (uint32_t it=MEM32(menu+0x14); it<MEM32(menu+0x18); it+=4) {
        uint32_t item=MEM32(it);
        if (item && item!=MEM32(menu+8)) MEM32(item+8)&=~0x30u;
    }
}

// Options is opened by both the main menu and the pause menu.
extern void __real_recomp_game_005EAD50(void);
void __wrap_recomp_game_005EAD50(void) {
    uint32_t menu=MEM32(g_esp+4);
    __real_recomp_game_005EAD50();
    if (!menu || MEM32(menu)!=0x62733c) return;
    uint32_t window=MEM32(menu+8), back=item_by_id(menu,OPTIONS_BACK);
    uint32_t video=item_by_id(menu,AUDIO_VIDEO), controls=item_by_id(menu,CONTROLS);
    if (!window || !controls || !video || !back || item_by_id(menu,VR)) return;
    if (!labels) labels=hle_heap_alloc(sizeof *labels,1);
    if (!labels) return;
    strcpy(labels->title,"VR");
    uint32_t item=add_item(menu,(MenuRecord){VR,BUTTON_TAG,0,70,217,30,0,0xff00b1},labels->title);
    if (!item) return;
    float pitch=MEMF(video+0x28)-MEMF(controls+0x28);
    MEMF(item+0x28)=MEMF(video+0x28)+pitch;
    MEMF(back+0x28)+=pitch;
    MEMF(window+0x20)+=pitch;
    MEMF(window+0x28)-=pitch*.5f;
}

// The Quest renderer ignores SetGammaRamp. Keep both widgets for the
// game's reset handler, but skip them when drawing and navigating.
static void hide_gamma(uint32_t menu) {
    uint32_t window=MEM32(menu+8), label=item_by_id(menu,GAMMA_LABEL), slider=item_by_id(menu,GAMMA_SLIDER);
    if (!window || !label || !slider) return;
    MEM32(label+8)&=~0x30u;
    MEM32(slider+8)&=~0x30u;

    // Close the gap below Particles and keep the shorter panel centred.
    float gap=30*MEMF(0x6bd88c);
    for (uint32_t it=MEM32(menu+0x14); it<MEM32(menu+0x18); it+=4) {
        uint32_t item=MEM32(it);
        if (item && item!=window && MEMF(item+0x28)>MEMF(slider+0x28))
            MEMF(item+0x28)-=gap;
    }
    MEMF(window+0x20)-=gap;
    MEMF(window+0x28)+=gap*.5f;
}

static void refresh_values(uint32_t menu) {
    display_labels();
    for (unsigned i=0;i<VR_COUNT;++i) {
        uint32_t item=item_by_id(menu,RESOLUTION+i);
        if (item) MEM32(item+0x10)=hle_va(labels->values[i]);
    }
}

// optionsa.mnu has four selectors (113..116). Append two more so both
// widget order and ID order follow the rows when navigating with the stick.
static void vr_settings(uint32_t menu, uint32_t reset, uint32_t back) {
    uint32_t window=MEM32(menu+8), video=item_by_id(menu,49), controls=item_by_id(menu,70);
    uint32_t divider=item_by_id(menu,6), footer=item_by_id(menu,7);
    if (!window || !video || !controls || !divider || !footer) return;
    for (unsigned i=0;i<VR_COUNT;++i)
        if (!item_by_id(menu,200+i)) return;
    for (unsigned id=RESOLUTION;id<TURN;++id)
        if (!item_by_id(menu,id)) return;
    if (!reserve_items(menu,2)) return;
    for (unsigned id=TURN;id<=CROSSHAIR;++id) {
        MenuRecord selector={id,SELECT_TAG,225,0,200,25,263,0x1f00b1};
        if (!add_item(menu,selector,labels->values[id-RESOLUTION])) return;
    }
    MEM32(menu+0x28)=VR;
    hide_items(menu);
    MEM32(window+0x10)=hle_va(labels->title);
    MEMF(window+0x28)=120*MEMF(0x6bd88c);
    MEMF(window+0x20)=360*MEMF(0x6bd88c);
    strcpy(labels->video,"Video");
    strcpy(labels->controls,"Controls");
    MEM32(video+0x10)=hle_va(labels->video);
    MEM32(controls+0x10)=hle_va(labels->controls);
    show_row(video,10);
    show_row(divider,163);
    show_row(controls,170);
    show_row(footer,265);
    const char *captions[]={"Resolution","Refresh Rate","Lens Flare","Subtitles","Stick Turning","Crosshair"};
    const float rows[]={42,72,102,132,202,232};
    for (unsigned i=0;i<VR_COUNT;++i) {
        uint32_t caption=item_by_id(menu,200+i), value=item_by_id(menu,RESOLUTION+i);
        strcpy(labels->captions[i],captions[i]);
        MEM32(caption+0x10)=hle_va(labels->captions[i]);
        show_row(caption,rows[i]+2);
        // Keep native cycling in range. Our action supplies the actual label.
        MEM32(value+0x40)=MEM32(value+0x44)=263;
        centre_button(value,225,200);
        show_row(value,rows[i]);
    }
    show_row(reset,278);
    show_row(back,278);
    refresh_values(menu);
    menu_focus(menu,RESOLUTION);
}

// Reuse the game's option window and navigation. The PC binding editor
// listens for DirectInput keys, so it must never run on the Touch page.
static int page;
static const char *const key_names[TK_COUNT]={
    "A","B","X","Y","Left grip","Right grip","Left trigger","Right trigger",
    "Left stick click","Right stick click"
};
static const char *const tab_names[]={"On Foot","In a Car","Guide"};
static const int captions[TK_COUNT]={200,201,76,202,203,204,205,75,71,72};
static const int notes[]={49,70,100,73,74};

void layout_labels(void) {
    if (!labels) return;
    static const char *const actions[LAYOUT_COUNT][TK_COUNT]={
        {"Climb / Jump","Reload","Map","Interact / Enter car","Inventory","Crouch",
         "Toggle scope","Fire / Attack","Toggle run","View / Objectives"},
        {"Handbrake","Speed limiter","Map","Stop engine / Exit","Look left","Look right",
         "Brake / Reverse","Accelerate","Horn","Change camera"}
    };
    snprintf(labels->touch_title,sizeof labels->touch_title,"Quest Touch - %s",tab_names[page]);
    if (page==GUIDE) {
        static const char *const guide[TK_COUNT][2]={
            {"Navigate","Left stick"}, {"Confirm","A"}, {"Back","B"},
            {"Move cursor","Right stick"}, {"Click","Right trigger"},
            {"Pause","Left Menu button"}, {"Skip cutscene","A"},
            {"VR / Flat screen","Click both sticks"},
            {"Aim on foot (1st / 3rd)","Right hand / Head"},
            {"VR melee","Grip + punch / swing R"}
        };
        for (int i=0; i<TK_COUNT; ++i) {
            strcpy(labels->actions[i],guide[i][0]);
            strcpy(labels->buttons[i],guide[i][1]);
        }
        return;
    }
    const uint8_t *keys=layouts[page].key;
    for (int i=0; i<TK_COUNT; ++i) {
        strcpy(labels->actions[i],actions[page][i]);
        strcpy(labels->buttons[i],capture_button.state && capture_button.slot==i ?
               "Press a button" : key_names[keys[i]]);
    }
    char (*text)[80]=labels->notes;
    const char *map=key_names[keys[TK_X]];
    strcpy(text[0],capture_button.state ? "Press a button or Menu to cancel" : "Press A, then a Touch button to swap");
    if (page==LAYOUT_FOOT) {
        strcpy(labels->reset,"Reset on foot");
        if (display.flat) {
            strcpy(labels->actions[TK_R3],"Objectives");
            strcpy(text[1],"Left stick to move. Right stick to aim.");
            snprintf(text[2],80,"%s + left / right to switch weapons.",map);
            strcpy(text[4],"Click both sticks to return to VR.");
        } else {
            strcpy(labels->actions[TK_LG],"Unassigned");
            snprintf(labels->actions[TK_RG],sizeof labels->actions[TK_RG],"Crouch (+ %s)",map);
            strcpy(labels->actions[TK_RT],"Fire / Throw");
            strcpy(text[1],"Left stick to move. Right stick to turn.");
            strcpy(text[2],"Right stick up / down: weapons or scope zoom.");
            strcpy(text[4],"Hold the view button for objectives.");
        }
        snprintf(text[3],80,"%s + up / down to holster / drop.",map);
    } else {
        strcpy(labels->reset,"Reset car");
        strcpy(text[1],"Left stick to steer. Right stick for gears.");
        snprintf(text[2],80,"%s + left / right to shift gears.",map);
        snprintf(text[3],80,"%s + down for manual gears.",map);
        strcpy(text[4],"Hold both look buttons to look back.");
    }
}

static void layout_changed(void) {
    layout_labels();
    if (!save_layouts()) strcpy(labels->notes[0],"Save failed. Changes last until restart.");
}

void layout_finish(int key) {
    int slot=capture_button.slot;
    capture_button.state=CAPTURE_IDLE;
    if (page==GUIDE) return;
    if (key<0) {
        layout_labels();
        return;
    }
    layout_assign(&layouts[page],slot,key);
    layout_changed();
}

static void layout_page(uint32_t menu, int next) {
    page=next;
    capture_button.state=CAPTURE_IDLE;
    layout_labels();
    hide_items(menu);
    for (int i=0; i<=GUIDE; ++i) {
        uint32_t tab=item_by_id(menu,TAB+i);
        strcpy(labels->tabs[i],tab_names[i]);
        MEM32(tab+0x10)=hle_va(labels->tabs[i]);
        centre_button(tab,20+i*145,130);
        show_row(tab,14);
    }
    show_row(item_by_id(menu,6),45);
    for (int i=0; i<TK_COUNT; ++i) {
        uint32_t label=item_by_id(menu,captions[i]);
        MEM32(label+0x10)=hle_va(labels->actions[i]);
        float y=page==GUIDE ? 62+i*37 : 53+i*26;
        show_row(label,y+2);
        if (page==GUIDE) show_row(item_by_id(menu,GUIDE_TEXT+i),y+2);
        else show_row(item_by_id(menu,BINDING+i),y);
    }
    if (page!=GUIDE) {
        for (int i=0; i<5; ++i) {
            uint32_t label=item_by_id(menu,notes[i]);
            MEM32(label+0x10)=hle_va(labels->notes[i]);
            if (i) {
                MEM32(label+8)&=~0xfu;
                MEMF(label+0x20)=18*MEMF(0x6bd88c);
            }
            show_row(label,i ? 324+i*22 : 316);
        }
        uint32_t reset=item_by_id(menu,RESET);
        MEM32(reset+0x10)=hle_va(labels->reset);
        centre_button(reset,25,125);
        show_row(reset,445);
    }
    show_row(item_by_id(menu,7),434);
    show_row(item_by_id(menu,BACK),445);
}

static void touch_settings(uint32_t menu) {
    uint32_t window=MEM32(menu+8);
    if (!window || !item_by_id(menu,6) || !item_by_id(menu,7)) return;
    for (int i=0; i<=GUIDE; ++i) if (!item_by_id(menu,TAB+i)) return;
    for (int i=0; i<5; ++i) if (!item_by_id(menu,notes[i])) return;
    for (int i=0; i<TK_COUNT; ++i) if (!item_by_id(menu,captions[i])) return;
    if (!reserve_items(menu,2*TK_COUNT)) return;
    for (int i=0; i<TK_COUNT; ++i) {
        MenuRecord button={BINDING+i,BUTTON_TAG,222,0,210,25,0,0x1f0081};
        MenuRecord text={GUIDE_TEXT+i,TEXT_TAG,246,0,20,18,0,0xff0000};
        if (!add_item(menu,button,labels->buttons[i]) || !add_item(menu,text,labels->buttons[i])) return;
    }
    MEM32(menu+0x28)=CONTROLS;
    MEM32(window+0x10)=hle_va(labels->touch_title);
    MEMF(window+0x28)=35*MEMF(0x6bd88c);
    MEMF(window+0x20)=530*MEMF(0x6bd88c);
    layout_page(menu,LAYOUT_FOOT);
    menu_focus(menu,BINDING);
}

static void layout_action(uint32_t menu, uint32_t id) {
    if (id>=TAB && id<=TAB+GUIDE) layout_page(menu,id-TAB);
    else if (page!=GUIDE && id>=BINDING && id<BINDING+TK_COUNT) {
        capture_button=(TouchCapture){CAPTURE_RELEASE,id-BINDING};
        layout_labels();
    } else if (page!=GUIDE && id==RESET) {
        layouts[page]=(TouchLayout)DEFAULT_LAYOUT;
        layout_changed();
    }
}

extern void __real_recomp_game_005E0AD0(void);
void __wrap_recomp_game_005E0AD0(void) {
    uint32_t id=MEM32(g_esp+4);
    if ((id==VR || id==CONTROLS) && labels) MEM32(g_esp+4)=AUDIO_VIDEO;
    __real_recomp_game_005E0AD0();
    if (id!=AUDIO_VIDEO && id!=VR && id!=CONTROLS) return;
    uint32_t child=MEM32(0x6bd890);
    if (!child || MEM32(child)!=0x62742c) return;
    uint32_t reset=item_by_id(child,RESET), back=item_by_id(child,BACK);
    if (!reset || !back) return;
    centre_button(reset,25,156);
    centre_button(back,386,54);
    if (id==AUDIO_VIDEO) hide_gamma(child);
    if (id==VR && labels) vr_settings(child,reset,back);
    if (id==CONTROLS && labels) touch_settings(child);
}

extern void __real_recomp_game_005E0D40(void);
void __wrap_recomp_game_005E0D40(void) {
    uint32_t menu=g_ecx, id=MEM32(g_esp+4);
    if (MEM32(menu+0x28)==CONTROLS && labels) {
        if (id==BACK) {
            capture_button.state=CAPTURE_IDLE;
            __real_recomp_game_005E0D40();
        } else {
            MEM32(g_esp+4)=0;
            __real_recomp_game_005E0D40();
            layout_action(menu,id);
        }
        return;
    }
    if (MEM32(menu+0x28)!=VR || (id!=RESET && (id<RESOLUTION || id>CROSSHAIR))) {
        __real_recomp_game_005E0D40();
        return;
    }
    // Consume the event without applying a stock preset or resetting audio.
    MEM32(g_esp+4)=0;
    __real_recomp_game_005E0D40();
    if (id==RESOLUTION) display.selected=(display.selected+1)%display.count;
    if (id==REFRESH && display.rate_count) display.rate=(display.rate+1)%display.rate_count;
    if (id==LENS_FLARE) display.lens_flare=!display.lens_flare;
    if (id==SUBTITLES) display.subtitles=!display.subtitles;
    if (id==TURN) display.snap_degrees=next_turn(display.snap_degrees);
    if (id==CROSSHAIR) display.crosshair=!display.crosshair;
    if (id==RESET) display_reset(&display);
    refresh_values(menu);
    display.changed=1;
}

// Focused menu widgets request the red underline at 0x60453e with
// style bit 0. Keep focus and alignment intact when drawing the VR outline.
extern void __real_recomp_game_00603880(void);
void __wrap_recomp_game_00603880(void) {
    MenuFocus focus;
    if ((MEM32(g_esp+28)&1) && fam_touch_mode()==TOUCH_MENU && fam_menu_focus(&focus))
        MEM32(g_esp+28)&=~1u;
    __real_recomp_game_00603880();
}
