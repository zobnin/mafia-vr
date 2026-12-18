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
    int w=0,h=0,crosshair=1;
    float hz=0;
    if (f) {
        // Older profiles have only the first three fields.
        if (fscanf(f,"%5d %5d %8f %d",&w,&h,&hz,&crosshair)<3) w=h=0, hz=0;
        fclose(f);
    }
    display_restore(&display,w,h,hz);
    display.crosshair=crosshair!=0;
}

void display_save(void) {
    char path[1024], tmp[1032];
    snprintf(path,sizeof path,"%s/quest-display.cfg",fam_user_dir());
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    EyeSize s=display.sizes[display.selected];
    FILE *f=fopen(tmp,"w");
    if (f) {
        int ok=fprintf(f,"%d %d %.2f %d\n",s.width,s.height,display.rates[display.rate],display.crosshair)>0;
        if (fclose(f)==0 && ok && rename(tmp,path)==0) return;
        remove(tmp);
    }
    perror("[display] save");
}

// Game 1.2, optionsa.mnu. Use the same 'stxt' and 'bsel' factories,
// focus order, fonts, mouse and keyboard handlers as the video presets.
enum { RESOLUTION=104, REFRESH=105, CROSSHAIR=106, RESET_DEFAULTS=90 };
typedef struct {
    uint32_t id, type;
    float x,y,w,h;
    uint32_t text, flags;
} MenuRecord;
_Static_assert(sizeof(MenuRecord)==32,"MNU item");
typedef struct {
    MenuRecord record;
    char size[32],hz[32],sight[4],resolution[32],refresh[32],crosshair[32];
} Labels;
static Labels *labels;

void display_labels(void) {
    if (!labels) return;
    EyeSize s=display.sizes[display.selected];
    snprintf(labels->size,sizeof labels->size,"%d x %d",s.width,s.height);
    if (display.rate_count)
        snprintf(labels->hz,sizeof labels->hz,"%.0f Hz",display.rates[display.rate]);
    else strcpy(labels->hz,"System");
    strcpy(labels->sight,display.crosshair ? "On" : "Off");
}

static uint32_t item_by_id(uint32_t menu, unsigned id) {
    for (uint32_t it=MEM32(menu+0x14); it<MEM32(menu+0x18); it+=4) {
        uint32_t item=MEM32(it);
        if (item && MEM32(item+4)==id) return item;
    }
    return 0;
}

static uint32_t factory(uint32_t tag) {
    for (uint32_t p=MEM32(0x6bd8b0); p; p=MEM32(p+12))
        if (MEM32(p+8)==tag) return MEM32(p);
    return 0;
}

static void add_control(uint32_t menu, uint32_t create, MenuRecord record, char *text) {
    labels->record=record;
    uint32_t ecx=g_ecx, edx=g_edx;
    g_ecx=hle_va(&labels->record);
    g_edx=MEM32(menu+8);
    uint32_t item=hle_call_guest(create,0,NULL);
    g_ecx=ecx;
    g_edx=edx;
    if (!item) return;
    // The constructor registered the child with its window. The menu
    // also keeps a flat vector for events and destruction (0x5ea4a5).
    MEM32(MEM32(menu+0x18))=item;
    MEM32(menu+0x18)+=4;
    if (record.type==0x6273656c) {
        // A single valid stock string ID keeps the original cycling
        // handler in range. The action callback supplies the live value.
        MEM32(item+0x40)=MEM32(item+0x44)=record.text;
    }
    MEM32(item+0x10)=hle_va(text);
}

static void move_row(uint32_t menu, int id, float y) {
    uint32_t item=item_by_id(menu,id);
    if (!item) return;
    float scale;
    memcpy(&scale,hle_ptr(0x6bd88c),4);
    float position=y*scale;
    memcpy(hle_ptr(item+0x28),&position,4);
}

extern void __real_recomp_game_005E0BC0(void);
void __wrap_recomp_game_005E0BC0(void) {
    uint32_t menu=g_ecx;
    __real_recomp_game_005E0BC0();
    uint32_t stxt=0x73747874, bsel=0x6273656c;
    uint32_t label=factory(stxt), button=factory(bsel);
    uint32_t heading=item_by_id(menu,49), caption=item_by_id(menu,200);
    // Check layout and free vector capacity before changing anything.
    if (!label || !button || !heading || !caption || !MEM32(menu+8) || !item_by_id(menu,110) ||
        !item_by_id(menu,116) || item_by_id(menu,RESOLUTION) || item_by_id(menu,REFRESH) ||
        item_by_id(menu,CROSSHAIR) || MEM32(menu+0x1c)<MEM32(menu+0x18)+5*4) {
        fprintf(stderr,"[display] incompatible Audio & Video layout\n");
        return;
    }
    if (!labels) labels=hle_heap_alloc(sizeof *labels,1);
    if (!labels) return;
    strcpy(labels->resolution,"VR Resolution");
    strcpy(labels->refresh,"Refresh Rate");
    strcpy(labels->crosshair,"Crosshair");
    display_labels();
    // Reuse the second "Video" heading as a normal row caption.
    MEM32(heading+8)=MEM32(caption+8);
    MEM32(heading+0x20)=MEM32(caption+0x20);
    MEM32(heading+0x10)=hle_va(labels->resolution);
    move_row(menu,49,60);
    const int captions[]={200,201,76,202,203,204,205};
    for (int i=0; i<7; ++i) {
        move_row(menu,captions[i],129+23*i);
        move_row(menu,110+i,129+23*i);
    }
    move_row(menu,75,290);
    move_row(menu,80,294);
    add_control(menu,label,(MenuRecord){206,stxt,30,83,20,18,0,0xff0030},labels->refresh);
    add_control(menu,label,(MenuRecord){207,stxt,30,106,20,18,0,0xff0030},labels->crosshair);
    add_control(menu,button,(MenuRecord){RESOLUTION,bsel,200,60,160,23,263,0x1f00b1},labels->size);
    add_control(menu,button,(MenuRecord){REFRESH,bsel,200,83,160,23,263,0x1f00b1},labels->hz);
    add_control(menu,button,(MenuRecord){CROSSHAIR,bsel,200,106,160,23,263,0x1f00b1},labels->sight);
    fprintf(stderr,"[display] Audio & Video: %s, %s, crosshair %s\n",labels->size,labels->hz,labels->sight);
}

extern void __real_recomp_game_005E0D40(void);
void __wrap_recomp_game_005E0D40(void) {
    uint32_t menu=g_ecx, id=MEM32(g_esp+4);
    __real_recomp_game_005E0D40();
    if (!labels || (id!=RESOLUTION && id!=REFRESH && id!=CROSSHAIR && id!=RESET_DEFAULTS)) return;
    uint32_t size=item_by_id(menu,RESOLUTION), rate=item_by_id(menu,REFRESH), sight=item_by_id(menu,CROSSHAIR);
    if (!size || !rate || !sight) return;
    if (id==RESOLUTION) display.selected=(display.selected+1)%display.count;
    if (id==REFRESH && display.rate_count) display.rate=(display.rate+1)%display.rate_count;
    if (id==CROSSHAIR) display.crosshair=!display.crosshair;
    if (id==RESET_DEFAULTS) display_restore(&display,0,0,0);
    display_labels();
    MEM32(size+0x10)=hle_va(labels->size);
    MEM32(rate+0x10)=hle_va(labels->hz);
    MEM32(sight+0x10)=hle_va(labels->sight);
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
