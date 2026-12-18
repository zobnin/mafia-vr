#pragma once
#include <math.h>
#include <string.h>
#include "quest.h"

typedef struct { int width, height; } EyeSize;
enum { MAX_SIZES = 5, MAX_RATES = 16 };
typedef struct {
    EyeSize sizes[MAX_SIZES];
    float rates[MAX_RATES];
    int count, rate_count, selected, rate, default_rate;
    int crosshair, changed;
} QuestDisplay;

extern QuestDisplay display;
void display_load(void);
void display_save(void);
void display_labels(void);

// The main menu has 30-unit hit boxes on a 25-unit pitch. Font 1's
// visible capitals occupy roughly 16%..78% of each box. Centre the
// outline on that band and keep the full track height for sliders.
static inline void menu_outline(float box[4], const MenuFocus *focus) {
    const float *rect = focus->rect;
    float centre = .5f, height = rect[3], padding = 1.85f/600.f;
    if (focus->font == 1) {
        // Regular labels centre on row 13 of the 28-row font1 cell.
        // Shift by half the extra height of any descenders.
        const char *text = focus->text ? focus->text : "";
        int descent = strpbrk(text,"gjpqy,;/\\") ? 2 : strpbrk(text,"Q()[]") ? 1 : 0;
        centre = (13.f + .5f*descent)/28.f;
        height *= .62f;
        padding = 3.2f/600.f;
    }
    // Clip-space centre and half extents, with equal padding above and below.
    box[0] = 2*rect[0] + rect[2] - 1;
    box[1] = 1 - 2*(rect[1] + centre*rect[3]);
    box[2] = rect[2] + .007f;
    box[3] = height + 2*padding;
}

static inline void add_size(QuestDisplay *d, EyeSize s, EyeSize limit) {
    if (s.width <= 0 || s.height <= 0 || s.width > limit.width || s.height > limit.height ||
        d->count >= MAX_SIZES) return;
    for (int i=0; i<d->count; ++i)
        if (d->sizes[i].width==s.width && d->sizes[i].height==s.height) return;
    d->sizes[d->count++] = s;
}

// Screen pixels per eye. OpenXR's maximum swapchain extent is a resource
// limit and can be many times larger than the physical panel.
static inline void display_sizes(QuestDisplay *d, const char *model, EyeSize suggested, EyeSize limit) {
    EyeSize native = suggested;
    if (!strcmp(model,"Quest 3")) native = (EyeSize){2064,2208};
    if (!strcmp(model,"Quest 2") || !strcmp(model,"Quest 3S")) native = (EyeSize){1832,1920};
    add_size(d,native,limit);
    if (suggested.width<=native.width && suggested.height<=native.height)
        add_size(d,suggested,limit);
    add_size(d,(EyeSize){1440,1440},limit);
    add_size(d,(EyeSize){1280,1280},limit);
}

static inline int rate_index(const QuestDisplay *d, float hz) {
    for (int i=0; i<d->rate_count; ++i)
        if (fabsf(d->rates[i]-hz)<.1f) return i;
    return -1;
}

static inline void display_restore(QuestDisplay *d, int w, int h, float hz) {
    d->crosshair = 1;
    d->selected = 0;
    for (int i=0; i<d->count; ++i)
        if (d->sizes[i].width == w && d->sizes[i].height == h) d->selected = i;
    int index = rate_index(d,hz);
    d->rate = index < 0 ? d->default_rate : index;
}
