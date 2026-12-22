// Synthetic 4DS trees. The two-part tree has an off-centre trunk and
// explicit back faces like 4smrk01. A juniper uses a single quad.
#include <assert.h>
#include <stdio.h>
#include "../native/trees.h"

static void check_tree(unsigned parts) {
    uint8_t file[1024]={'4','D','S',0,29}, original[1024];
    file[14]=parts;
    size_t p=16;
    for (unsigned i=0; i<parts; ++i) {
        const char *map=parts==1 ? "1JALOVEC.BMP" : i ? "1SMRK1.BMP" : "^KURA01.BMP";
        file[p+44]=strlen(map);
        memcpy(file+p+45,map,strlen(map));
        p+=45+strlen(map);
    }
    size_t frame=p;
    file[p]=2;
    file[p+2]=1;
    file[p+3]=4;
    p+=50;
    memcpy(file+p,"\007BBRD=y!",8);
    file[p+10]=1;
    file[p+15]=4*parts;
    p+=17;
    TreeVertex v[8]={
        {0,0,0,0,0,-1,0,1}, {1,0,0,0,0,-1,1,1},
        {0,4,0,0,0,-1,0,0}, {1,4,0,0,0,-1,1,0},
        {-3,4,0,0,0,-1,0,1}, {3,4,0,0,0,-1,1,1},
        {-3,12,0,0,0,-1,0,0}, {3,12,0,0,0,-1,1,0}
    };
    unsigned count=4*parts;
    memcpy(file+p,v,count*sizeof *v);
    p+=count*sizeof *v;
    file[p++]=parts;
    for (unsigned i=0; i<parts; ++i) {
        const unsigned corners[]={2,3,0,1,0,3,0,3,2,3,0,1};
        unsigned faces=parts==1 ? 2 : 4;
        file[p]=faces;
        p+=2;
        for (unsigned j=0; j<3*faces; ++j,p+=2) file[p]=4*i+corners[j];
        file[p]=i+1;
        p+=2;
    }
    file[p]=file[p+4]=1;
    const char tail[]="Dummy01";
    memcpy(file+p+5,tail,sizeof tail);
    size_t size=p+5+sizeof tail;
    memcpy(original,file,sizeof file);
    assert(cross_tree_model(file,size,size)==size && !memcmp(file,original,sizeof file));
    for (size_t n=0; n<=p+5; ++n)
        assert(cross_tree_model(file,n,sizeof file)==n && !memcmp(file,original,sizeof file));
    file[61]='X'; // unrelated material on the same billboard
    assert(cross_tree_model(file,size,sizeof file)==size);
    memcpy(file,original,sizeof file);

    size_t out=cross_tree_model(file,size,sizeof file);
    assert(out>size && cross_tree_model(file,out,sizeof file)==out);
    assert(file[frame+3]==0 && file[frame+50]==0);
    assert(file[19]&16);
    if (parts==2) assert(file[75]&16);
    assert(tree_u16(file+frame+58)==2*count);
    p=frame+60;
    assert(!memcmp(file+p,v,count*sizeof *v));
    for (unsigned i=0; i<count; ++i) {
        TreeVertex other;
        memcpy(&other,file+p+(count+i)*sizeof other,sizeof other);
        assert(other.x==.5f && other.y==v[i].y && other.z==v[i].x-.5f);
        assert(other.nx==1 && other.nz==0 && other.u==v[i].u && other.v==v[i].v);
    }
    p+=2*count*sizeof *v;
    assert(file[p++]==parts);
    for (unsigned i=0; i<parts; ++i,p+=28) {
        assert(tree_u16(file+p)==4 && tree_u16(file+p+26)==i+1);
        for (unsigned j=0; j<6; ++j) {
            unsigned index=tree_u16(file+p+2+2*j);
            assert(index>=4*i && index<4*i+4);
            assert(tree_u16(file+p+14+2*j)==index+count);
        }
    }
    assert(out==p+sizeof tail && !memcmp(file+p,tail,sizeof tail));
}

int main(void) {
    check_tree(1);
    check_tree(2);
    puts("Crossed tree models OK");
}
