#pragma once

#include <stdint.h>
#include <string.h>

// Steam 1.2 tree models have one billboard with a trunk and a crown.
// Junipers use one card for both. Convert the cached 4DS to a static mesh
// before LS3D allocates its buffers, keeping one face group per material.
typedef struct { float x, y, z, nx, ny, nz, u, v; } TreeVertex;

static inline unsigned tree_u16(const uint8_t *p) { return p[0] | (unsigned)p[1]<<8; }

static inline size_t cross_tree_model(uint8_t *data, size_t size, size_t capacity) {
    if (size > capacity || size < 16 || memcmp(data,"4DS",4) || tree_u16(data+4)!=29)
        return size;
    unsigned parts=tree_u16(data+14);
    if (parts!=1 && parts!=2) return size;
    size_t material[2], p=16;
    for (unsigned i=0; i<parts; ++i) {
        if (size-p<45) return size;
        material[i]=p;
        unsigned len=data[p+44];
        p+=45;
        if (size-p<len) return size;
        if (!i) {
            if (parts==1) {
                if (len!=12 || memcmp(data+p,"1JALOVEC.BMP",12)) return size;
            } else if (len!=11 || (memcmp(data+p,"^KURA01.BMP",11) &&
                                   memcmp(data+p,"^KURA02.BMP",11))) return size;
        }
        p+=len;
    }

    // Frame count, visual subtype, flags, parent, transform and name.
    if (size-p<50 || (tree_u16(data+p)!=1 && tree_u16(data+p)!=2) ||
        data[p+2]!=1 || data[p+3]!=4 || tree_u16(data+p+6)!=0) return size;
    size_t subtype=p+3, props=p+50+data[p+49];
    unsigned count=4*parts;
    if (props>size || size-props<17+count*sizeof(TreeVertex)+1 ||
        memcmp(data+props,"\007BBRD=y!",8) || tree_u16(data+props+8)!=0 ||
        data[props+10]!=1 || tree_u16(data+props+15)!=count) return size;

    TreeVertex vertices[16];
    memcpy(vertices,data+props+17,count*sizeof(TreeVertex));
    p=props+17+count*sizeof(TreeVertex);
    if (data[p++]!=parts) return size;
    // The spruces can have explicit reversed triangles. Use two-sided
    // materials for all trees and emit each triangle only once per plane.
    uint16_t groups[2][14];
    for (unsigned i=0; i<parts; ++i) {
        if (size-p<2) return size;
        unsigned faces=tree_u16(data+p), base=4*i;
        if ((faces!=2 && faces!=4) || size-p<4+6*faces ||
            tree_u16(data+p+2+6*faces)!=i+1) return size;
        groups[i][0]=4;
        groups[i][13]=i+1;
        for (unsigned j=0; j<6; ++j) {
            unsigned index=tree_u16(data+p+2+2*j);
            if (index<base || index>=base+4) return size;
            groups[i][1+j]=index;
            groups[i][7+j]=index+count;
        }
        p+=4+6*faces;
    }
    if (size-p<6 || memcmp(data+p,"\1\0\0\0\1",5)) return size; // Y axis, mode 1
    p+=5;

    // Several trunks are off-centre relative to the foliage. Rotate both
    // parts about the same trunk centre, including their lighting normals.
    float x=0, z=0;
    for (unsigned i=0; i<4; ++i) { x+=vertices[i].x*.25f; z+=vertices[i].z*.25f; }
    for (unsigned i=0; i<count; ++i) {
        TreeVertex v=vertices[i];
        vertices[count+i]=(TreeVertex){x-(v.z-z),v.y,z+(v.x-x),-v.nz,v.ny,v.nx,v.u,v.v};
    }

    // Keep any following collision dummy and the end-of-file animation flag.
    size_t bytes=2*count*sizeof(TreeVertex), tail=props+10+bytes+1+parts*sizeof groups[0];
    if (tail>capacity || size-p>capacity-tail) return size;
    memmove(data+tail,data+p,size-p);
    for (unsigned i=0; i<parts; ++i) data[material[i]+3]|=0x10; // two-sided
    data[subtype]=0; // ordinary mesh
    data[props]=0;   // remove BBRD property
    memmove(data+props+1,data+props+8,7); // no instance, one LOD and its distance
    data[props+8]=2*count;
    data[props+9]=0;
    memcpy(data+props+10,vertices,bytes);
    data[props+10+bytes]=parts;
    memcpy(data+props+10+bytes+1,groups,parts*sizeof groups[0]);
    return tail+(size-p);
}
