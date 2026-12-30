#pragma once

#include "body.h"
#include "body_mesh.h"
#include <stddef.h>

// Read only the cutscene outfits from the player's installed Game 1.2 data.
// No dependency on the scene graph or on the lifetime of the loading buffer.
enum Outfit { ORIGINAL, SUIT, HAT, COAT, TAXI, WORK, OUTFITS };
enum { COSTUME_TEXTURES=12, COSTUME_GROUPS=10, HAND_POINTS=97, HAND_SHAPES=4 };
typedef struct {
    float p[3], normal[3], uv[2];
} CostumePoint;
typedef struct {
    float p[3];
    uint8_t color[4];
    float uv[2];
} CostumeLit;
typedef struct {
    unsigned first, end, parent;
    float inverse[16];
} CostumeBone;
typedef struct {
    unsigned first, count, material;
} CostumeGroup;
typedef struct {
    unsigned count, groups, materials, indices;
    BodyCut cut;
    CostumePoint bind[BODY_VERTICES];
    float weight[BODY_VERTICES];
    CostumeBone bone[BODY_JOINTS];
    unsigned hand[2];
    CostumePoint shape[2][HAND_POINTS][HAND_SHAPES];
    CostumeGroup group[COSTUME_GROUPS];
    uint16_t index[BODY_INDICES];
    char paint[COSTUME_TEXTURES][32];
} Costume;

enum Outfit costume_match(unsigned count,const BodyCut *source);
int costume_decode(Costume *model,enum Outfit outfit,const void *bytes,size_t size);
void costume_pose(CostumeLit *out,const Costume *model,const BodyPose *pose,
                  const BodyHand hand[2],const float light[3]);

// A successful substitution consumes all of the original material groups.
// A missing outfit or paint leaves the entire existing VR pose in place.
typedef struct {
    const Costume *model;
    const CostumeLit *vertices;
    BodyCut cut;
    unsigned texture[COSTUME_TEXTURES];
    int submitted;
} CostumeDraw;
CostumeDraw *quest_costume(const BodyCut *source,const uint8_t *vertices,unsigned count,unsigned stride);
int costume_prepare(CostumeDraw *draw,const BodyCut *source,const BodyPose *pose,
                    const BodyHand hands[2],const uint8_t *vertices,unsigned count,unsigned stride);
