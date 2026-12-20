#include <stdio.h>
#include <stdlib.h>
#include "display.h"
#include "quest.h"
#include "win32hle.h"
#include "familia.h"

QuestDisplay display;

void display_load(void) {
    char path[1024];
    snprintf(path,sizeof path,"%s/quest-display.cfg",fam_user_dir());
    FILE *f = fopen(path,"r");
    int w=0,h=0,crosshair=1,degrees=-1;
    float hz=0;
    if (f) {
        char line[128], extra;
        while (fgets(line,sizeof line,f)) {
            int x,y;
            float rate;
            line[strcspn(line,"\r\n")]=0;
            if (sscanf(line,"resolution=%5dx%5d %c",&x,&y,&extra)==2) w=x,h=y;
            else if (sscanf(line,"refresh_hz=%8f %c",&rate,&extra)==1) hz=rate;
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
    controls_restore(&display,crosshair,degrees);
}

void display_save(void) {
    char path[1024], tmp[1032];
    snprintf(path,sizeof path,"%s/quest-display.cfg",fam_user_dir());
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    EyeSize s=display.sizes[display.selected];
    FILE *f=fopen(tmp,"w");
    if (f) {
        fprintf(f,"resolution=%dx%d\nrefresh_hz=%.2f\ncrosshair=%s\n",
                s.width,s.height,display.rates[display.rate],display.crosshair ? "on" : "off");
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
       RESET=90, BACK=91, RESOLUTION=113, REFRESH, TURN, CROSSHAIR };
typedef struct {
    uint32_t id, type;
    float x,y,w,h;
    uint32_t text, flags;
} MenuRecord;
_Static_assert(sizeof(MenuRecord)==32,"MNU item");
typedef struct {
    MenuRecord record;
    char title[8], video[16], controls[16];
    char captions[4][32], values[4][32];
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
    if (display.snap_degrees)
        snprintf(values[2],sizeof values[2],"Snap %d deg",display.snap_degrees);
    else strcpy(values[2],"Smooth");
    strcpy(values[3],display.crosshair ? "On" : "Off");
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

// The button factory registers a child of the window. Reserve space in the
// menu's separate vector for input and destruction, as at 0x5ea4a5.
static int reserve_button(uint32_t menu) {
    if (MEM32(menu+0x18)<MEM32(menu+0x1c)) return 1;
    uint32_t old=MEM32(menu+0x14), used=MEM32(menu+0x18)-old;
    uint32_t bytes=used+4, items=hle_call_guest(0x6106fc,1,&bytes);
    if (!items) return 0;
    memcpy(hle_ptr(items),hle_ptr(old),used);
    MEM32(menu+0x14)=items;
    MEM32(menu+0x18)=items+used;
    MEM32(menu+0x1c)=items+bytes;
    hle_call_guest(0x60fcf6,1,&old);
    return 1;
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
    uint32_t tag=0x62757474, factory=MEM32(0x6bd8b0); // butt
    while (factory && MEM32(factory+8)!=tag) factory=MEM32(factory+12);
    if (!factory || !reserve_button(menu)) return;
    if (!labels) labels=hle_heap_alloc(sizeof *labels,1);
    if (!labels) return;
    strcpy(labels->title,"VR");
    labels->record=(MenuRecord){VR,tag,0,70,217,30,0,0xff00b1};
    uint32_t ecx=g_ecx, edx=g_edx;
    g_ecx=hle_va(&labels->record);
    g_edx=window;
    uint32_t item=hle_call_guest(MEM32(factory),0,NULL);
    g_ecx=ecx;
    g_edx=edx;
    if (!item) return;
    MEM32(MEM32(menu+0x18))=item;
    MEM32(menu+0x18)+=4;
    MEM32(item+0x10)=hle_va(labels->title);
    float pitch=MEMF(video+0x28)-MEMF(controls+0x28);
    MEMF(item+0x28)=MEMF(video+0x28)+pitch;
    MEMF(back+0x28)+=pitch;
    MEMF(window+0x20)+=pitch;
    MEMF(window+0x28)-=pitch*.5f;
}

static void refresh_values(uint32_t menu) {
    display_labels();
    for (unsigned i=0;i<4;++i) {
        uint32_t item=item_by_id(menu,RESOLUTION+i);
        if (item) MEM32(item+0x10)=hle_va(labels->values[i]);
    }
}

// Reuse the original window, four cycling buttons and footer from a fresh
// optionsa.mnu instance. Its parent ID selects the VR action handler.
static void vr_settings(uint32_t menu, uint32_t reset, uint32_t back) {
    uint32_t window=MEM32(menu+8), video=item_by_id(menu,49), controls=item_by_id(menu,70);
    uint32_t divider=item_by_id(menu,6), footer=item_by_id(menu,7);
    if (!window || !video || !controls || !divider || !footer) return;
    for (unsigned i=0;i<4;++i)
        if (!item_by_id(menu,202+i) || !item_by_id(menu,RESOLUTION+i)) return;
    MEM32(menu+0x28)=VR;
    for (uint32_t it=MEM32(menu+0x14); it<MEM32(menu+0x18); it+=4) {
        uint32_t item=MEM32(it);
        if (item && item!=window) MEM32(item+8)&=~0x30u;
    }
    MEM32(window+0x10)=hle_va(labels->title);
    MEMF(window+0x28)=150*MEMF(0x6bd88c);
    MEMF(window+0x20)=300*MEMF(0x6bd88c);
    strcpy(labels->video,"Video");
    strcpy(labels->controls,"Controls");
    MEM32(video+0x10)=hle_va(labels->video);
    MEM32(controls+0x10)=hle_va(labels->controls);
    show_row(video,10);
    show_row(divider,103);
    show_row(controls,110);
    show_row(footer,205);
    const char *captions[]={"Resolution","Refresh Rate","1st Person Turn","Crosshair"};
    const float rows[]={42,72,142,172};
    for (unsigned i=0;i<4;++i) {
        uint32_t caption=item_by_id(menu,202+i), value=item_by_id(menu,RESOLUTION+i);
        strcpy(labels->captions[i],captions[i]);
        MEM32(caption+0x10)=hle_va(labels->captions[i]);
        show_row(caption,rows[i]+2);
        // Keep native cycling in range. Our action supplies the actual label.
        MEM32(value+0x40)=MEM32(value+0x44)=263;
        centre_button(value,225,200);
        show_row(value,rows[i]);
    }
    show_row(reset,218);
    show_row(back,218);
    refresh_values(menu);
    uint32_t ecx=g_ecx, first=RESOLUTION;
    g_ecx=menu;
    hle_call_guest(0x5eb1c0,1,&first);
    g_ecx=ecx;
}

extern void __real_recomp_game_005E0AD0(void);
void __wrap_recomp_game_005E0AD0(void) {
    uint32_t id=MEM32(g_esp+4);
    if (id==VR && labels) MEM32(g_esp+4)=AUDIO_VIDEO;
    __real_recomp_game_005E0AD0();
    if (id!=AUDIO_VIDEO && id!=VR) return;
    uint32_t child=MEM32(0x6bd890);
    if (!child || MEM32(child)!=0x62742c) return;
    uint32_t reset=item_by_id(child,RESET), back=item_by_id(child,BACK);
    if (!reset || !back) return;
    centre_button(reset,25,156);
    centre_button(back,386,54);
    if (id==VR && labels) vr_settings(child,reset,back);
}

extern void __real_recomp_game_005E0D40(void);
void __wrap_recomp_game_005E0D40(void) {
    uint32_t menu=g_ecx, id=MEM32(g_esp+4);
    if (MEM32(menu+0x28)!=VR || (id!=RESET && (id<RESOLUTION || id>CROSSHAIR))) {
        __real_recomp_game_005E0D40();
        return;
    }
    // Consume the event without applying a stock preset or resetting audio.
    MEM32(g_esp+4)=0;
    __real_recomp_game_005E0D40();
    if (id==RESOLUTION) display.selected=(display.selected+1)%display.count;
    if (id==REFRESH && display.rate_count) display.rate=(display.rate+1)%display.rate_count;
    if (id==TURN) display.snap_degrees=next_turn(display.snap_degrees);
    if (id==CROSSHAIR) display.crosshair=!display.crosshair;
    if (id==RESET) display_reset(&display);
    refresh_values(menu);
    display.changed=1;
}

// All three Controls pages rebuild their footer. Centre the labels in
// non-overlapping buttons so the VR focus outline follows the same bounds.
extern void __real_recomp_game_005E14A0(void);
void __wrap_recomp_game_005E14A0(void) {
    uint32_t menu=g_ecx;
    __real_recomp_game_005E14A0();
    const float buttons[][2]={{17,66},{121,38},{202,56},{297,156},{478,54}};
    for (unsigned i=0;i<5;++i) {
        uint32_t item=item_by_id(menu,50+i);
        if (item) centre_button(item,buttons[i][0],buttons[i][1]);
    }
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
