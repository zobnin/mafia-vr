// Host checks for the cockpit replacement. No headset or game data needed.
#include <assert.h>
#include <stdio.h>
#include "../native/wheel.h"

static void check_fit(int mirror) {
    // The two sides of the card may have separate vertices and extra UVs.
    struct { WheelCorner corner; float uv2[2]; } data[8];
    for (int i=0; i<8; ++i) {
        int u=i&1, v=(i>>1)&1;
        float x=(u-.5f)*.38f, y=(v-.5f)*.38f;
        data[i].corner=(WheelCorner){{mirror ? -x : x, y, -.44f-.06f*y},
                                    0xff80a0c0,{u,v}};
    }
    WheelFit f;
    const uint8_t *p=(const uint8_t *)data;
    uint16_t idx[]={0,1,2, 1,3,2, 6,5,4, 6,7,5};
    assert(wheel_fit(&f,p,sizeof data[0],8,idx,12));
    assert(fabsf(f.local[0]-.19f)<1e-6f);
    assert(fabsf(f.local[14]+.44f)<1e-6f);
    assert(f.local[10]>.18f && f.local[9]>0);
    assert(fabsf(f.light[1]-160.f/255)<1e-6f);
    float rim[16];
    wheel_rim(rim,&f,VOLANT,0);
    assert(fabsf(rim[0]-.19f*.9125f)<1e-6f && rim[14]==f.local[14]);
    wheel_rim(rim,&f,FMV_VOLANT2,0);
    assert(fabsf(rim[0]-.19f*.952f*.94f)<1e-6f);
    for (int i=0; i<3; ++i)
        assert(fabsf(rim[12+i]-f.local[12+i]+.05f*f.local[8+i])<1e-6f);
    assert(wheel_fit(&f,p,sizeof data[0],4,idx,6));
    assert(!wheel_fit(&f,p,sizeof data[0],7,idx,12));
    assert(!wheel_fit(&f,p,sizeof data[0],8,idx,9));
    for (int i=4; i<8; ++i) data[i].corner.uv[0]=1-data[i].corner.uv[0];
    assert(!wheel_fit(&f,p,sizeof data[0],8,idx,12));
    assert(wheel_flat_fit(&f,p,sizeof data[0],8,idx,12));
    wheel_rim(rim,&f,FMV_VOLANT2,1);
    assert(fabsf(rim[0]-.19f*.925f)<1e-6f && rim[14]==f.local[14]);
    assert(!wheel_flat_fit(&f,p,sizeof data[0],7,idx,12));
    data[7].corner.xyz[2]+=.02f;
    assert(!wheel_flat_fit(&f,p,sizeof data[0],8,idx,12));
    for (int i=4; i<8; ++i) data[i].corner.uv[0]=1-data[i].corner.uv[0];
    assert(!wheel_fit(&f,p,sizeof data[0],8,idx,12));
    data[0].corner.uv[0]=.27f;
    assert(!wheel_fit(&f,p,sizeof data[0],8,idx,6));
}

// A minimal 4DS fixture with an offset wheel and a long column.
static void check_model(void) {
    uint8_t file[512]={ '4','D','S',0,29 };
    file[14]=1;
    file[60]=5;
    memcpy(file+61,"A.bmp",5);
    size_t p=66;
    file[p]=file[p+2]=1;
    p+=50;
    file[p+3]=1;
    file[p+8]=4;
    p+=10;
    WheelVertex verts[4]={
        {{-.18f,0,-.25f},{0,0,-1},{0,0}}, {{.18f,0,-.25f},{0,0,-1},{1,0}},
        {{0,.16f,-.24f},{0,0,-1},{.5f,1}}, {{0,0,.12f},{0,1,0},{.5f,.5f}}
    };
    memcpy(file+p,verts,sizeof verts);
    p+=sizeof verts;
    const uint8_t groups[]={1,2,0, 0,0,1,0,2,0, 0,0,2,0,3,0, 1,0};
    memcpy(file+p,groups,sizeof groups);
    size_t size=p+sizeof groups;
    WheelMesh m;
    assert(wheel_decode(&m,file,size,"a.bmp"));
    assert(m.ni==3 && m.nv==4 && m.indices[2]==2);
    assert(fabsf(m.vertices[0].p[0]+1)<.0001f && m.vertices[0].p[2]==0);
    assert(fabsf(m.vertices[2].p[2]-.01f/.18f)<.0001f);
    for (size_t i=0; i<size; ++i) assert(!wheel_decode(&m,file,i,"a.bmp"));
    assert(!wheel_decode(&m,file,size,"b.bmp"));
    file[p+3]=4;
    assert(!wheel_decode(&m,file,size,"a.bmp"));
}

int main(void) {
    check_fit(0);
    check_fit(1);
    check_model();
    assert(wheel_kind("taxi")==VOLANT && wheel_kind("ForAfo")==VOLANT);
    assert(wheel_kind("BLACKHA")==FMV_VOLANT && wheel_kind("fordtTud")==FMV_VOLANT);
    assert(wheel_kind("cad_road")==FMV_VOLANT2 && wheel_kind("TruckBx")==FMV_VOLANT2);
    assert(wheel_kind(NULL)==VOLANT);
    puts("Steering wheel checks passed");
}
