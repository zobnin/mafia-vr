// Lazy, render-only resources. All reads go through the game's own mounts.
#include <GLES3/gl3.h>
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"
#include "gl_thread.h"
#include "quest.h"
#include "costume.h"

typedef struct {
    int tried;
    Costume *model;
    GLuint texture[COSTUME_TEXTURES];
} OutfitCache;
static OutfitCache wardrobe[OUTFITS];
static const char *const paths[OUTFITS]={
    [SUIT]="models\\tommyhigh.4ds", [HAT]="models\\tommyhighhat.4ds",
    [COAT]="models\\tommyhighcoathat.4ds", [TAXI]="models\\tommytaxidriverhigh.4ds",
    [WORK]="models\\tommydelnikhigh.4ds"
};

typedef struct { SDL_Surface *rgba; GLuint texture; } Paint;
static int upload(void *arg) {
    Paint *paint=arg;
    SDL_Surface *rgba=paint->rgba;
    GLint saved;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&saved);
    glGenTextures(1,&paint->texture);
    if (!paint->texture) return 0;
    glBindTexture(GL_TEXTURE_2D,paint->texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,rgba->w,rgba->h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba->pixels);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D,saved);
    return 1;
}

enum { LIMIT=1024*1024 };
static GLuint texture(void *buffer,const char *name) {
    // The two hands, the shoes and most of the suits share maps.
    static struct { char name[32]; GLuint texture; } maps[COSTUME_TEXTURES*(OUTFITS-1)];
    static unsigned used;
    for (unsigned i=0;i<used;++i)
        if (!strcasecmp(maps[i].name,name)) return maps[i].texture;
    if (used>=sizeof maps/sizeof *maps) return 0;
    char path[40];
    snprintf(path,sizeof path,"maps\\%s",name);
    unsigned size=quest_read_asset(buffer,LIMIT,path);
    if (!size && name[0]=='@') {
        snprintf(path,sizeof path,"maps\\%s",name+1);
        size=quest_read_asset(buffer,LIMIT,path);
    }
    if (!size) return 0;
    SDL_Surface *bmp=SDL_LoadBMP_RW(SDL_RWFromConstMem(buffer,size),1);
    if (!bmp) return 0;
    Paint paint={.rgba=SDL_ConvertSurfaceFormat(bmp,SDL_PIXELFORMAT_RGBA32,0)};
    SDL_FreeSurface(bmp);
    if (!paint.rgba) return 0;
    int ok=fam_glt_call(upload,&paint);
    SDL_FreeSurface(paint.rgba);
    if (!ok) return 0;
    SDL_strlcpy(maps[used].name,name,sizeof maps[used].name);
    maps[used++].texture=paint.texture;
    return paint.texture;
}

static void load(OutfitCache *entry,enum Outfit id) {
    entry->tried=1;
    void *buffer=hle_heap_alloc(LIMIT,0);
    if (!buffer) return;
    Costume *m=malloc(sizeof *m);
    unsigned size=quest_read_asset(buffer,LIMIT,paths[id]);
    int ok=m && costume_decode(m,id,buffer,size);
    for (unsigned i=0;ok && i<m->groups;++i) {
        unsigned mat=m->group[i].material;
        entry->texture[mat]=texture(buffer,m->paint[mat]);
        ok=entry->texture[mat]!=0;
        if (!ok) fprintf(stderr,"[costume] missing texture %s\n",m->paint[mat]);
    }
    hle_heap_free(buffer);
    if (!ok) {
        fprintf(stderr,"[costume] unavailable %s (%u bytes), keeping original outfit\n",paths[id],size);
        free(m);
        return;
    }
    entry->model=m;
    fprintf(stderr,"[costume] loaded %s with both hands (%u vertices)\n",paths[id],m->count);
}

int costume_prepare(CostumeDraw *draw,const BodyCut *source,const BodyPose *pose,
                    const BodyHand hands[2],const uint8_t *vertices,unsigned count,unsigned stride) {
    enum Outfit id=costume_match(count,source);
    if (!id) return 0;
    OutfitCache *entry=&wardrobe[id];
    if (!entry->tried) load(entry,id);
    if (!entry->model) return 0;
    // Keep the scene's current light level and colour on the replacement.
    float light[3]={0};
    for (unsigned i=0;i<count;++i)
        for (int k=0;k<3;++k) light[k]+=vertices[i*stride+12+k];
    for (int k=0;k<3;++k) light[k]/=count;
    static CostumeLit lit[BODY_VERTICES];
    costume_pose(lit,entry->model,pose,hands,light);
    draw->model=entry->model;
    draw->vertices=lit;
    memcpy(draw->texture,entry->texture,sizeof draw->texture);
    draw->cut=entry->model->cut;
    draw->cut.eyeY=source->eyeY;
    draw->cut.eyeZ=source->eyeZ;
    memcpy(draw->cut.top,pose->posed[BACK3],sizeof draw->cut.top);
    return 1;
}
