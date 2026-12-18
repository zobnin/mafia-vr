#include <GLES3/gl3.h>
#include <SDL2/SDL.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "win32hle.h"
#include "quest.h"
#include "wheel.h"

static GLuint program;
static GLint eyes, transform, light, up, paint;
static enum WheelKind selected;
static const char *const models[] = {
    "models\\volant.4ds", "models\\FMVvolant.4ds", "models\\FMVvolant2.4ds"
};
typedef struct { GLuint vao; GLsizei count; GLint unit; int tried; } Prop;
static Prop props[WHEEL_COUNT];

void quest_select_wheel(const char *family) {
    static char last[32];
    if (!strncmp(last,family,sizeof last)) return;
    memcpy(last,family,sizeof last);
    selected = wheel_kind(family);
    fprintf(stderr,"[wheel] %.32s -> %s\n",family,models[selected]);
}

// Read through the running game's own rw_data.dll mounts on the game thread.
// The buffer is in guest memory. dtaRead stops at EOF and returns the byte count.
static unsigned read_asset(void *buf, unsigned limit, const char *name) {
    uint32_t va = hle_va(buf);
    SDL_strlcpy(buf,name,limit);
    uint32_t file = hle_call_guest(0x110018a0,2,(uint32_t[]){va,1});
    if (file == UINT32_MAX) return 0;
    uint32_t n = hle_call_guest(0x110025c0,3,(uint32_t[]){file,va,limit});
    hle_call_guest(0x110023e0,1,&file);
    return n < limit ? n : 0;
}

static void init_program(void) {
    const char *vs =
        "#version 300 es\n#extension GL_OVR_multiview2 : require\n"
        "layout(num_views=2) in;"
        "layout(location=0) in vec3 point;"
        "layout(location=1) in vec3 normal;"
        "layout(location=2) in vec2 uv;"
        "uniform mat4 modelView, eye[2];"
        "out vec3 N, V; out vec2 st;"
        "void main(){"
        " vec4 p=modelView*vec4(point,1.);"
        " gl_Position=eye[gl_ViewID_OVR]*p;"
        " N=normalize(mat3(modelView)*normal); V=-p.xyz; st=uv;"
        "}";
    const char *fs =
        "#version 300 es\nprecision mediump float;"
        "in vec3 N, V; in vec2 st;"
        "uniform vec3 light, up; uniform sampler2D paint;"
        "out vec4 pixel;"
        "void main(){"
        " vec3 n=normalize(N), v=normalize(V);"
        " float sky=dot(n,up)*.5+.5;"
        " float facing=clamp(dot(n,v),0.,1.);"
        " vec3 h=normalize(v+up*.55+cross(up,v)*.28);"
        " float window=pow(max(dot(n,h),0.),22.);"
        " vec3 base=texture(paint,st).rgb;"
        " vec3 c=base*(.24+.65*facing+.48*sky)+.11*window+.06*pow(facing,14.);"
        " pixel=vec4(c*(.32+light*1.16),1.);"
        "}";
    program = quest_program(vs,fs,"steering wheel");
    if (!program) return;
    eyes = glGetUniformLocation(program,"eye[0]");
    transform = glGetUniformLocation(program,"modelView");
    light = glGetUniformLocation(program,"light");
    up = glGetUniformLocation(program,"up");
    paint = glGetUniformLocation(program,"paint");
}

// The two Torus01 props use the same atlas. Reserve two units above the
// eight D3D stages and leave the bridge's active unit and bindings intact.
static int load_paint(int atlas, void *buf, unsigned limit, const char *path) {
    static GLuint textures[2];
    if (textures[atlas]) return 1;
    unsigned size=read_asset(buf,limit,path);
    if (!size) return 0;
    SDL_Surface *bmp=SDL_LoadBMP_RW(SDL_RWFromConstMem(buf,size),1);
    if (!bmp) return 0;
    SDL_Surface *rgba=SDL_ConvertSurfaceFormat(bmp,SDL_PIXELFORMAT_RGBA32,0);
    SDL_FreeSurface(bmp);
    if (!rgba) return 0;
    GLint active;
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glActiveTexture(GL_TEXTURE8+atlas);
    glGenTextures(1,&textures[atlas]);
    glBindTexture(GL_TEXTURE_2D,textures[atlas]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,rgba->w,rgba->h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba->pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    glActiveTexture(active);
    SDL_FreeSurface(rgba);
    return textures[atlas]!=0;
}

static void init_wheel(Prop *prop, enum WheelKind kind) {
    enum { LIMIT = 256*1024 };
    prop->tried = 1;
    int atlas = kind==FMV_VOLANT2;
    const char *path = atlas ? "maps\\FMVvol.bmp" : "maps\\2bh.bmp";
    void *buf=hle_heap_alloc(LIMIT,0);
    if (!buf) return;
    unsigned size=read_asset(buf,LIMIT,models[kind]);
    WheelMesh *mesh=malloc(sizeof *mesh);
    int ok=mesh && wheel_decode(mesh,buf,size,path+5) && load_paint(atlas,buf,LIMIT,path);
    hle_heap_free(buf);
    if (!ok) {
        fprintf(stderr,"[wheel] unavailable %s (%u bytes), keeping stock wheel\n",models[kind],size);
        free(mesh);
        return;
    }
    // Fit the centre of the grip to the hands. The thin Cadillac rim
    // has half the tube radius of the two Torus01 models. Align its
    // near edge as well so it clears the driver's knees at full lock.
    if (kind == FMV_VOLANT2) {
        for (unsigned i=0; i<mesh->nv; ++i) {
            float *pos=mesh->vertices[i].p;
            for (int j=0; j<3; ++j) pos[j]*=.94f;
            pos[2]-=.05f;
        }
    }
    if (!program) init_program();
    if (!program) { free(mesh); return; }
    prop->unit = 8+atlas;
    GLint saved;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&saved);
    glGenVertexArrays(1,&prop->vao);
    glBindVertexArray(prop->vao);
    GLuint buffers[2];
    glGenBuffers(2,buffers);
    glBindBuffer(GL_ARRAY_BUFFER,buffers[0]);
    glBufferData(GL_ARRAY_BUFFER,mesh->nv*sizeof(WheelVertex),mesh->vertices,GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,mesh->ni*sizeof(uint16_t),mesh->indices,GL_STATIC_DRAW);
    prop->count = mesh->ni;
    free(mesh);
    const size_t offsets[] = {offsetof(WheelVertex,p),offsetof(WheelVertex,normal),offsetof(WheelVertex,uv)};
    for (int i=0; i<3; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i,i==2 ? 2 : 3,GL_FLOAT,GL_FALSE,sizeof(WheelVertex),(const void *)offsets[i]);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER,saved);
    fprintf(stderr,"[wheel] loaded %s with %s (%d triangles)\n",models[kind],path,prop->count/3);
}

int quest_draw_wheel(const void *vertices, unsigned stride, unsigned count,
                     const void *indices, unsigned n, const float worldView[16],
                     const float view[16], const float projection[16], unsigned previous, int cull) {
    WheelFit fit;
    if (projection[11] <= .5f || !wheel_fit(&fit,vertices,stride,count,indices,n)) return 0;
    Prop *prop=&props[selected];
    if (!prop->tried) init_wheel(prop,selected);
    if (!prop->vao) return 0;
    float mv[16] = {0};
    for (int i=0; i<4; ++i)
        for (int j=0; j<4; ++j)
            for (int k=0; k<4; ++k)
                mv[4*i+j] += fit.local[4*i+k]*worldView[4*k+j];
    glUseProgram(program);
    quest_view_uniforms(eyes,-1,projection,0);
    glUniform1i(paint,prop->unit);
    glUniformMatrix4fv(transform,1,GL_FALSE,mv);
    glUniform3fv(light,1,fit.light);
    glUniform3f(up,view[1],view[5],view[9]);
    glBindVertexArray(prop->vao);
    if (cull) glDisable(GL_CULL_FACE);
    glDrawElements(GL_TRIANGLES,prop->count,GL_UNSIGNED_SHORT,NULL);
    if (cull) glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
    glUseProgram(previous);
    return 1;
}
