// Host-side tests. No SDL, Android runtime, game files or headset required.
#include <assert.h>
#include <stdio.h>
#include "../native/pov.h"
#include "../native/item_motion.h"
#include "../native/dashboard.h"
#include "../native/sprites.h"

static const XrPosef center = {.orientation.w=1};
static void equal(float a, float b) { assert(fabsf(a-b) < 0.00001f); }

static float ndc(const float m[16], float x, float y, float z, int i) {
    return (m[0+i]*x+m[4+i]*y+m[8+i]*z+m[12+i])/(m[3]*x+m[7]*y+m[11]*z+m[15]);
}

static void glass_tests(void) {
    const float chassis[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    // HEARSECA Box10 has a tilted, non-uniformly scaled basis. The rear
    // pane of CAD_FORD sits well behind the old 2.1 m cabin limit.
    const float hearse[16] = {-.949f,0,0,0, 0,.352f,.737f,0, 0,.720f,-.343f,0,
                              -.309f,1.20f,.592f,1};
    float rear[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, .005f,1.436f,-2.725f,1};
    float draw[16];
    CabinGlass glass = {.chassis=chassis, .open=always_open_cabin("HEARSECA")};
    assert(!cabin_window(&glass,hearse));
    assert(!cabin_window(&glass,rear));
    cabin_part(&glass,DEFORM_GLASS,1,hearse);
    memcpy(draw,hearse,sizeof draw);
    equal(glass_opacity(&glass,draw),.5f);
    equal(glass_opacity(NULL,draw),1.f); // exterior view
    draw[12]+=1.5f;
    equal(glass_opacity(&glass,draw),1.f); // another vehicle

    glass=(CabinGlass){.chassis=chassis,.open=always_open_cabin("CAD_FORD")};
    cabin_part(&glass,DEFORM_GLASS,0,rear);
    equal(glass_opacity(&glass,rear),1.f);
    cabin_part(&glass,DEFORM_GLASS,1,rear);
    equal(glass_opacity(&glass,rear),.12f);
    rear[14]-=.2f; // updated by LS3D after the scene draw begins
    memcpy(draw,rear,sizeof draw);
    assert(cabin_window(&glass,draw));
    glass.count=0;
    assert(!cabin_window(&glass,draw));

    assert(always_open_cabin("cad_road") && always_open_cabin("Cad_Phaeton"));
    assert(always_open_cabin("BUGATTI") && always_open_cabin("speedster"));
    assert(!always_open_cabin("HEARSEA") && !always_open_cabin("taxi"));
    assert(!always_open_cabin(NULL) && !always_open_cabin("unknown"));
    // A convertible can use the same model with the top up or down.
    glass=(CabinGlass){.chassis=chassis,.open=always_open_cabin("ForAro")};
    cabin_part(&glass,DEFORM_GLASS,1,hearse);
    equal(glass_opacity(&glass,hearse),.12f);
    cabin_part(&glass,DEFORM_ROOF,0,chassis);
    equal(glass_opacity(&glass,hearse),.5f);
    cabin_part(&glass,DEFORM_ROOF,1,chassis);
    equal(glass_opacity(&glass,hearse),.12f);
}

static void sprite_tests(void) {
    assert(upright_sprite("%retez1",0,2,0));
    assert(upright_sprite("street.lamp.blbrd",0,2,0));
    assert(upright_sprite("lamp.%kolule2",0,2,0));
    assert(upright_sprite("lamp.Object01",0,2,0));
    assert(upright_sprite("crane.Object01",1,1,1));
    assert(upright_sprite("gate.Mesh02x0",1,1,0));
    assert(!upright_sprite("tree.Object01",1,1,0));
    assert(!upright_sprite("lamp.glow01",0,2,0));
    assert(!upright_sprite("zabkoule05",0,2,0));
    assert(!upright_sprite("BILLBOARD08",1,2,0));

    uint32_t defs[93];
    for (int i=0; i<93; ++i) defs[i]=1000+i;
    assert(water_kind(defs,93,defs[19])==WATER_SURFACE);
    assert(water_kind(defs,93,defs[23])==WATER_BATH);
    assert(water_kind(defs,93,defs[31])==WATER_SURFACE);
    assert(water_kind(defs,93,defs[46])==WATER_SURFACE);
    for (int i=83; i<=85; ++i) assert(water_kind(defs,93,defs[i])==WATER_CREST);
    assert(water_kind(defs,93,defs[36])==WATER_NONE); // fountain
    assert(water_kind(defs,93,defs[43])==WATER_NONE); // splash
    assert(water_kind(defs,93,defs[87])==WATER_NONE); // hydrant
    assert(water_kind(defs,23,defs[23])==WATER_NONE);

    // A rolled and scaled particle, composed with a 90 degree camera turn.
    const float local[16] = {0,.2f,0,0, -.3f,0,0,0, 0,0,.4f,0, 0,0,0,1};
    const float camera[16] = {0,0,-1,0, 0,1,0,0, 1,0,0,0, 8,9,10,1};
    const float expected[16] = {0,.2f,0,0, 0,0,.3f,0, .4f,0,0,0, -546.72f,14.54f,-455.42f,1};
    float world[16];
    for (int pose=0; pose<2; ++pose) {
        XrPosef head = pose ? (XrPosef){.orientation={0,.6f,0,.8f},.position={.2f,0,0}} : center;
        tracked_camera(world,camera,center,head);
        memcpy(world+12,expected+12,4*sizeof(float));
        water_basis(world,local,camera,WATER_BATH);
        for (int i=0; i<16; ++i) equal(world[i],expected[i]);
    }
    water_basis(world,local,local,WATER_NONE);
    assert(!memcmp(world,expected,sizeof world));
    water_basis(world,local,camera,WATER_SURFACE);
    equal(world[1],0); equal(world[2],.2f);
    equal(world[4],-.3f); equal(world[5],0); equal(world[9],-.4f);
    assert(!memcmp(world+12,expected+12,4*sizeof(float)));

    const float model[16]={.4f,0,0,0, 0,.7f,0,0, 0,0,.9f,0, 0,0,0,1};
    for (int side=-1; side<=1; ++side) {
        float p[3]={8+side*2,2,10};
        memcpy(world+12,p,sizeof p);
        upright_basis(world,model,camera);
        equal(world[5],.7f); equal(world[4],0); equal(world[6],0);
        equal(dot3(world,world),.16f); equal(dot3(world+8,world+8),.81f);
        equal(dot3(world,world+8),0);
        if (side) equal(world[8],side*.9f);
        float crest[16];
        memcpy(crest,world,sizeof crest);
        water_basis(crest,model,camera,WATER_CREST);
        for (int j=0; j<16; ++j) equal(crest[j],world[j]);
        assert(!memcmp(world+12,p,sizeof p));
    }
}

static void hud_tests(void) {
    FrameRate rate = {0};
    for (int i=0; i<72; ++i) assert(!frame_rate(&rate,i*1000/72));
    assert(frame_rate(&rate,1000)==72);
    for (int i=1; i<36; ++i) assert(frame_rate(&rate,1000+i*1000/36)==72);
    assert(frame_rate(&rate,2000)==36);
    assert(!frame_rate(&rate,4500));
    ScreenVertex v[4] = {
        {.x=0, .y=0}, {.x=641, .y=0}, {.x=0, .y=481}, {.x=641, .y=481}
    };
    for (int i=0; i<4; ++i) v[i].color = 0xff000000;
    assert(hud_fade(v,640,480,0));
    for (int i=0; i<4; ++i) {
        v[i].x = (i&1) ? 643 : -2;
        v[i].y = (i&2) ? 483 : -2;
        v[i].color = 0x74000000;
    }
    assert(hud_fade(v,640,480,0));
    // record15i flashes orange. The same track fades to white in 08b and 20x.
    for (int i=0; i<4; ++i) v[i].color = 0x74ffd277;
    assert(hud_fade(v,640,480,0xffd277));
    assert(!hud_fade(v,640,480,0xffffff));
    v[2].color = 0xffffd277;
    assert(!hud_fade(v,640,480,0xffd277));  // gradient
    v[2].color = v[0].color;
    v[2].y = v[3].y = 60;
    assert(!hud_fade(v,640,480,0xffd277));  // narrow strip
    v[2] = v[3] = (ScreenVertex){.x=643,.y=483,.color=v[0].color};
    assert(!hud_fade(v,640,480,0xffd277));  // one corner missing
    for (int i=0; i<4; ++i) v[i].color = 0xffffffff;
    v[2].x = -2;
    assert(hud_fade(v,640,480,0xffffff));
    assert(!hud_fade(v,640,480,0));  // loading panel

    // The right eye's left edge constrains both eyes to the same angular size.
    XrView eyes[2] = {
        {.pose=center, .fov={atanf(-1.4f),atanf(.85f),atanf(.94f),atanf(-1.4f)}},
        {.pose=center, .fov={atanf(-.74f),atanf(1.4f),atanf(.94f),atanf(-1.4f)}}
    };
    eyes[0].pose.position.x = -.031f;
    eyes[1].pose.position.x = .031f;
    float m[2][16] = {{0}};
    hud_projection(m,center,eyes);
    for (int i=0; i<2; ++i) {
        assert(m[i][0] > .35f && m[i][5] > .25f);
        assert(fabsf(m[i][12])+m[i][0] <= .76001f);
        assert(fabsf(m[i][13])+m[i][5] <= .76001f);
        // Undo the asymmetric projection. Both eyes see the same drop.
        float up = tanf(eyes[i].fov.angleUp), down = tanf(eyes[i].fov.angleDown);
        equal(m[i][13]*(up-down) + up+down, -.42f);
    }
    equal(m[0][0]*2.25f,m[1][0]*2.14f);
    equal(m[0][5],m[1][5]);
    equal(m[1][12]-m[1][0],-.76f);
    equal(hud_offset(m[0],1)*2.25f,hud_offset(m[1],1)*2.14f);
    equal(hud_offset(m[0],1),-hud_offset(m[0],-1));
    equal(hud_offset(m[1],0),0);

    // Inset a complete instrument without scaling or moving lower gauges.
    for (int s=1; s<=2; ++s) {
        unsigned w=640*s, h=480*s;
        v[0]=(ScreenVertex){.x=23.2f*s,.y=23.2f*s,.rhw=.2f};
        v[3]=(ScreenVertex){.x=138.4f*s,.y=138.4f*s};
        assert(hud_inset(0,v,4,w,h,w,h)==1);
        v[0].rhw=1;
        assert(hud_inset(0,v,4,w,h,w,h)==1);
        v[0]=(ScreenVertex){.x=36.5f*s,.y=21*s,.rhw=1};
        v[3]=(ScreenVertex){.x=3.5f*s,.y=19*s};
        assert(hud_inset(0,v,4,w,h,w,h)==1);
        v[3].y=470*s;
        assert(!hud_inset(0,v,4,w,h,w,h));
        assert(hud_inset(0x6bf670,v,6,w,h,w,h)==-1);
        assert(hud_inset(0x6bf730,v,4,w,h,w,h)==-1);
        assert(hud_inset(0x6bf490,v,30,w,h,w,h)==-1);

        // Fair Play submits both sides of the circuit as closed line
        // strips. Their first vertex can be far outside the radar.
        ScreenVertex track[141] = {
            {.x=-420*s, .y=93*s, .z=.2f, .rhw=.5f, .color=0x7fffff7f},
        };
        unsigned side=144*w/800-4;
        int inset=hud_inset(0,track,141,w,h,side,side);
        assert(inset==1);
        assert(dash_slot(0,track,141,w,h,inset,0)==DASH_RADAR);
        assert(hud_inset(0,track,3,w,h,side,side)==1);
        assert(!hud_inset(0,track,141,w,h,w,h));
        assert(!hud_inset(0,track,141,w,h,side,side+1));
        track[0].rhw=1;
        assert(!hud_inset(0,track,141,w,h,side,side));
    }

    // A vehicle across the road and one facing forward. Enlargement
    // follows the vehicle's axes and leaves its centre and colour intact.
    for (int horizontal=0; horizontal<2; ++horizontal) {
        ScreenVertex marker[4];
        for (int i=0; i<4; ++i) {
            float side = (i&1) ? 1 : -1, end = (i&2) ? 2 : -2;
            v[i] = (ScreenVertex){.x=83+(horizontal ? end : side), .y=47+(horizontal ? -side : end),
                                  .z=.2f, .rhw=.5f, .color=0xffb0e0b0};
        }
        assert(radar_marker(marker,v));
        assert(hud_inset(0,v,4,640,480,111,111)==1);
        assert(hud_inset(0,v,4,640,480,640,480)==0);
        for (int i=0; i<4; ++i) {
            equal(marker[i].x-83,(v[i].x-83)*(horizontal ? 1.25f : 2));
            equal(marker[i].y-47,(v[i].y-47)*(horizontal ? 2 : 1.25f));
            assert(marker[i].color==v[i].color && marker[i].z==v[i].z && marker[i].rhw==v[i].rhw);
        }
        v[0].rhw = 1;
        assert(!radar_marker(marker,v));
    }
}

static void scope_tests(void) {
    const float p[16]={[10]=1.0003f,[11]=1,[14]=-.10003f};
    for (int side=-1; side<=1; side+=2) {
        XrView eye={.pose=center,.fov={-.83f+side*.1f,.83f+side*.1f,.87f,-.85f}};
        eye.pose.position.x=side*.032f;
        float lens[16], image[16], normal[16];
        scene_projection(normal,center,&eye,p,0);
        scene_projection(lens,center,&eye,p,1);
        assert(fabsf(ndc(normal,0,0,1,0)-ndc(lens,0,0,1,0))>.01f);
        for (int zoom=2; zoom<=8; zoom*=2) {
            scene_projection(image,center,&eye,p,zoom);
            for (int axis=0; axis<2; ++axis) {
                equal(ndc(image,0,0,100,axis),ndc(lens,0,0,2,axis));
                equal(ndc(image,.1f,-.2f,5,axis),ndc(lens,.1f*zoom,-.2f*zoom,5,axis));
            }
            equal(ndc(image,.1f,-.2f,5,2),ndc(normal,.1f,-.2f,5,2));
        }
    }
    float rolled[16]={0,1,0,0, -.8f,0,.6f,0, .6f,0,.8f,0, 1,2,3,1};
    level_scope(rolled);
    equal(rolled[0],.8f); equal(rolled[1],0); equal(rolled[2],-.6f);
    equal(rolled[5],1); equal(rolled[8],.6f); equal(rolled[10],.8f);
    equal(rolled[12],1); equal(rolled[13],2); equal(rolled[14],3);
}

static void flare_tests(void) {
    const float p[16]={[0]=.6564f,[5]=.6564f,[10]=1.0003f,[11]=1,[14]=-.10003f};
    const float lamp[3]={6,5,1};
    // Camera looking along world +X. The lamp is 2 m ahead and 1 m up.
    const float camera[16]={0,0,-1,0, 0,1,0,0, 1,0,0,0, 4,4,1.5f,1};
    XrView eyes[2]={
        {.pose=center,.fov={-.97f,.77f,.88f,-.85f}},
        {.pose=center,.fov={-.77f,.97f,.88f,-.85f}}
    };
    eyes[0].pose.position.x=-.032f;
    eyes[1].pose.position.x=.032f;
    float glow[2][16];
    for (int k=0;k<4;k++) {
        float cx=(k&1) ? 272.2f : 402.5f, cy=(k&1) ? 144.6f : 203;
        int zoom=k>=2 ? 4 : 0;
        assert(flare_projection(glow,center,eyes,camera,lamp,p,cx,cy,640,480,zoom));
        float x=(2*cx+1)/640-1, y=1-(2*cy+1)/480;
        for (int i=0;i<2;i++) {
            float world[16];
            scene_projection(world,center,&eyes[i],p,zoom);
            for(int axis=0;axis<3;axis++)
                equal(ndc(glow[i],x,y,-1,axis),ndc(world,.5f,1,2,axis));
        }
    }
    const float behind[3]={3,5,1};
    assert(!flare_projection(glow,center,eyes,camera,behind,p,320,240,640,480,0));
    assert(!flare_projection(glow,center,eyes,camera,lamp,p,320,240,0,480,0));
}

static void cockpit_tests(void) {
    const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    float wheel[16]={0};
    wheel[13]=-.46f; wheel[14]=1;
    Dashboard dash={0};
    dash_place(&dash,identity,identity,identity,wheel,"TAXI");
    assert(!dash.ready && dash.cabin==STANDARD_CABIN);
    float clip[2][16], m[2][16], before[2][16];
    float p[16]={[10]=1.00055f,[14]=-.15508f};
    assert(!dash_projection((float[16]){[10]=1,[14]=0})); // circuit sky
    assert(!dash_projection((float[16]){[10]=1.00033f,[14]=-1.00033f}));
    assert(dash_projection(p));
    XrView eye={.pose=center,.fov={atanf(-1),atanf(1),atanf(1),atanf(-1)}};
    for (int i=0;i<2;i++) {
        eye.pose.position.x=i?.032f:-.032f;
        eye_projection(clip[i],center,&eye,p);
    }
    dash_project(&dash,clip);
    assert(dash.ready);
    for(int id=DASH_RADAR;id<=DASH_FPS;++id) {
        dash_instrument(&dash,id,m);
        assert(m[0][15]>.5f && m[0][15]<1.2f);
        assert(ndc(m[0],0,0,0,0)>ndc(m[1],0,0,0,0));
        equal(ndc(m[0],0,0,0,1),ndc(m[1],0,0,0,1));
        equal(ndc(m[0],0,0,1,2),ndc(m[0],0,0,-1,2));
        assert(fabsf(ndc(m[0],0,0,0,2))<1);
    }
    dash_instrument(&dash,DASH_DIALS,before);
    wheel[0]=-1; wheel[5]=-1;
    dash_place(&dash,identity,identity,identity,wheel,"TAXI");
    dash_project(&dash,clip);
    dash_instrument(&dash,DASH_DIALS,m);
    assert(!memcmp(m,before,sizeof m));
    float camera[16];
    memcpy(camera,identity,sizeof camera);
    camera[12]=.18f;
    dash_place(&dash,identity,identity,camera,wheel,"TAXI");
    dash_project(&dash,clip);
    dash_instrument(&dash,DASH_DIALS,m);
    assert(ndc(m[0],0,0,0,0)<ndc(before[0],0,0,0,0)-.1f);

    ScreenVertex v[4]={{.x=7,.y=454},{.x=27,.y=470},{.x=24,.y=454},{.x=350,.y=235}};
    uint16_t ids[]={0,1,2,3};
    const uint8_t *ix=(const uint8_t*)ids;
    assert(dash_slot(0x6bed10,v,4,640,480,0,0)==DASH_DIALS);
    assert(dash_slot(0,v,4,640,480,1,0)==DASH_RADAR);
    assert(dash_slot(0,v,4,640,480,-1,0)==DASH_WATCH);
    assert(!dash_slot(0,v,4,640,480,0,0));
    assert(dash_text(v,4,ix,3,640,480,0)==DASH_STATUS);
    assert(!dash_text(v,4,ix,4,640,480,0));
    assert(!dash_text(v,2,ix,3,640,480,0));

    // At the start of 06-03 the total time fits the cash rectangle.
    ScreenVertex time[4]={{.x=675,.y=30},{.x=792,.y=30},{.x=675,.y=60},{.x=792,.y=60}};
    assert(dash_text(time,4,ix,4,800,600,0)==DASH_CASH);
    assert(!dash_text(time,4,ix,4,800,600,HUD_RACE_TIMES));
    assert(dash_text(v,4,ix,3,640,480,HUD_RACE_TIMES)==DASH_STATUS);
    ScreenVertex damage[4]={[0]={.x=368,.y=568},[3]={.x=431,.y=591}};
    assert(!dash_slot(0,damage,4,800,600,0,0));
    assert(dash_slot(0,damage,4,800,600,0,HUD_DAMAGE)==DASH_DAMAGE);
    damage[3].x=370;
    assert(dash_slot(0,damage,4,800,600,0,HUD_DAMAGE)==DASH_DAMAGE);

    // 04-02, After the Briefing. Two passengers move the first row to
    // y=516. Its digits begin at 520, with the action icon above both.
    for (int scale=1;scale<=3;scale++) {
        ScreenVertex team[4]={{.x=7*scale,.y=516*scale},{.x=127*scale,.y=591*scale},
                              {.x=22*scale,.y=520*scale},{.x=123*scale,.y=588*scale}};
        assert(dash_text(team,4,ix,4,800*scale,600*scale,0)==DASH_STATUS);
        team[0]=(ScreenVertex){.x=9*scale,.y=474*scale};
        team[3]=(ScreenVertex){.x=42*scale,.y=507*scale};
        assert(dash_slot(0,team,4,800*scale,600*scale,0,0)==DASH_STATUS);
    }

    ScreenVertex radar[4]={[0]={.x=100,.y=101},[3]={.x=102,.y=101}};
    assert(dash_contact(radar,800,600));
    radar[0].x+=64; radar[3].x+=64;
    assert(!dash_contact(radar,800,600));
    // The outer edge of the dial must also fit the left eye's nasal FOV.
    dash_place(&dash,identity,identity,identity,wheel,"TAXI");
    dash_project(&dash,clip);
    dash_instrument(&dash,DASH_WATCH,m);
    assert(ndc(m[0],.95f,.7f,0,0)<.8f);

    // Measured column pivots in 06-03 (race) and 05-04 (Lucas Bertone).
    // Check the visible dial edges in both eyes and the gap between them.
    for (int race=0;race<=1;race++) {
        wheel[12]=race ? .0081f : -.0006f;
        wheel[13]=race ? -.2840f : -.2954f;
        wheel[14]=race ? .3483f : .4887f;
        dash_place(&dash,identity,identity,identity,wheel,race ? "MILLER" : "BUGATTI");
        assert(!dash.ready && dash.cabin==(race ? MILLER_CABIN : BUGATTI_CABIN));
        dash_project(&dash,clip);
        dash_instrument(&dash,DASH_RADAR,before);
        dash_instrument(&dash,DASH_DIALS,m);
        for (int i=0;i<2;i++) {
            equal(m[i][15],before[i][15]);
            assert(m[i][15]>.3f && m[i][15]<.4f);
            assert(ndc(before[i],29.f/400-1,0,0,0)>-.8f);
            assert(ndc(m[i],791.f/400-1,0,0,0)<.8f);
            assert(ndc(before[i],173.f/400-1,0,0,0)<ndc(m[i],552.f/400-1,0,0,0));
        }
    }
    dash_place(&dash,identity,identity,identity,NULL,"TAXI");
    assert(!dash.ready && dash.cabin==STANDARD_CABIN);
    equal(dash.to_view[14],.61f);
}

static int swing_input(Swing *s,int kind,const XrPosef *pose,XrQuaternionf view,
                       float dt,enum SwingPhase phase,int blocked) {
    return swing_hands(s,kind,NULL,pose,(XrPosef){.orientation=view},dt,blocked ? SWING_BLOCKED : phase,0);
}

static void punch_tests(int hz,int kind) {
    float dt=1.f/hz;
    XrQuaternionf front=center.orientation, left=yaw_origin(center,1.5707963f).orientation;
    XrPosef p=center;
    Swing s={0};
    int down=0, events=0;
    // Two short extensions and returns. The second punch follows a
    // 90-degree head turn with the controller still tilted sideways.
    for (int punch=0;punch<2;punch++) {
        XrQuaternionf view=punch ? left : front;
        p.orientation=punch ? front : left;
        for (int i=0;i<hz;i++) {
            float t=i*dt;
            float reach=fminf(.20f,fmaxf(0,2.2f*fminf(t-.2f,.7f-t)));
            p.position=(XrVector3f){punch ? -reach : 0,0,punch ? 0 : -reach};
            int press=swing_input(&s,kind,&p,view,dt,0,0);
            events+=press&&!down;
            down=press;
            if (press) assert(t>.2f && t<.4f);
        }
        assert(events==punch+1 && !down);
    }
    // Turning either pose, moving sideways or back, and a slow reach
    // must leave the virtual trigger up.
    for (int i=0;i<hz;i++) {
        p.orientation=yaw_origin(center,10*i*dt).orientation;
        XrQuaternionf view=i<hz/4 ? p.orientation : front;
        if (i>=hz/4 && i<hz/2) p.position.x+=2.5f*dt;
        if (i>=hz/2) p.position.z+=(i<3*hz/4 ? 2.5f : -.9f)*dt;
        assert(!swing_input(&s,kind,&p,view,dt,0,0));
    }
    // A single sample, lost tracking, busy player or the map modifier
    // cannot complete a gesture or queue it for later.
    p.position.z-=3.f*dt;
    assert(!swing_input(&s,kind,&p,front,dt,0,0));
    assert(!swing_input(&s,kind,NULL,front,dt,0,0));
    for (int i=0;i<hz/8;i++) {
        p.position.z-=2.5f*dt;
        assert(!swing_input(&s,kind,&p,front,dt,0,0));
    }
    for (int block=0;block<2;block++) {
        for (int i=0;i<hz/5;i++)
            assert(!swing_input(&s,kind,&p,front,dt,0,0));
        for (int i=0;i<hz/8;i++) {
            p.position.z-=2.5f*dt;
            assert(!swing_input(&s,kind,&p,front,dt,block,!block));
        }
    }
    for (int i=0;i<hz/5;i++)
        assert(!swing_input(&s,kind,&p,front,dt,0,0));
    // Changing items also cancels a pulse that is still in progress.
    for (int i=0;i<hz/8;i++) {
        p.position.z-=2.5f*dt;
        if (swing_input(&s,kind,&p,front,dt,0,0)) break;
    }
    assert(s.strike.speed && s.pulse>0);
    assert(!swing_input(&s,ITEM_BAT,&p,front,dt,0,0) && !s.strike.speed);
    for (int kind=0;kind<=7;kind++) {
        if (punch_item(kind) || swing_item(kind)) continue;
        for (int i=0;i<hz/2;i++) {
            if (i>=hz/4) p.position.z-=2.5f*dt;
            assert(!swing_input(&s,kind,&p,front,dt,0,0));
        }
    }
}

static void bare_hand_tests(int hz) {
    float dt=1.f/hz;
    for (int motion=0;motion<12;++motion) {
        Swing s={0};
        XrPosef left=center,right=center;
        int down=0,events=0;
        for (int i=0;i<hz;i++) {
            float t=i*dt;
            float reach=fmaxf(0,fminf(.24f,3.8f*fminf(t-.16f,.68f-t)));
            if (motion==0 || motion==1) left.position.z=-reach;
            if (motion==1) right.position.z=-reach; // simultaneous
            if (motion==2) left.position.x=reach;   // inward hook
            if (motion==3) right.position.x=-reach;
            if (motion==4) left.position.z=3.8f*fmaxf(0,t-.16f); // moving away
            if (motion==5) right.position.x=-.8f*fmaxf(0,t-.16f);
            if (motion==6) { left.position.y=reach; left.position.z=-.32f*reach; }
            if (motion==7) right.position.y=reach; // lift in place
            XrPosef head=center;
            if (motion==8) head.position.z=right.position.z=left.position.z=-reach;
            if (motion==9) head.position.z=reach; // leaning back, hands still
            if (motion==10) left.position.z=-reach; // open palm
            if (motion==11) {
                // Straight jab toward -X while looking down after a quarter turn.
                head.orientation=(XrQuaternionf){-.5f,.5f,.5f,.5f};
                left.position.x=-reach;
            }
            int press=swing_hands(&s,ITEM_FISTS,&left,&right,head,dt,SWING_READY,motion==10);
            if (press && !down) {
                ++events;
                assert(t<.3f && s.strike.side==(motion==1 || motion==3));
            }
            down=press;
        }
        assert(events==(motion<4 || motion==6 || motion==11));
    }
    // Closing the grip at the start of a jab needs no extra quiet frame.
    Swing jab={0};
    XrPosef fist=center;
    for (int i=0;i<3;i++)
        assert(!swing_hands(&jab,ITEM_FISTS,&fist,NULL,center,dt,SWING_READY,1));
    for (int i=0;i<hz/8 && !jab.pulse;++i) {
        fist.position.z-=2.2f*dt;
        swing_hands(&jab,ITEM_FISTS,&fist,NULL,center,dt,SWING_READY,0);
    }
    assert(jab.pulse>0 && !jab.strike.side);
    // Loss of the striking hand cancels its queued hit, even if the
    // other controller remains tracked the whole time.
    Swing s={0};
    XrPosef left=center;
    for (int i=0;i<hz/4;i++) {
        left.position.z=-fminf(.24f,fmaxf(0,2.5f*(i*dt-.12f)));
        assert(!swing_hands(&s,ITEM_FISTS,&left,&center,center,dt,SWING_RECOVERY,0));
    }
    assert(s.pending>0);
    assert(!swing_hands(&s,ITEM_FISTS,NULL,&center,center,dt,SWING_READY,0));
    assert(!s.pending);
}

static void swing_series_tests(int hz, int kind) {
    float dt=1.f/hz;
    XrPosef p=center;
    Swing s={0};
    int down=0, events=0;
    // Four distinct movements. The next one starts shortly before
    // the previous clip ends, alternating standing and walking clips.
    for (int i=0;i*dt<.2f+4*.78f;i++) {
        float t=i*dt-.2f;
        int n=t<0 ? 0 : (int)(t/.78f);
        float u=t-n*.78f;
        float turn=fminf(1,fmaxf(0,u/.13f));
        if (punch_item(kind))
            p.position.z=-.18f*fmaxf(0,fminf(turn,(.42f-u)/.13f));
        else {
            float reach=fminf(1,fmaxf(0,u/.065f));
            p=yaw_origin(center,.6632251f*(n%2 ? 1-turn : turn));
            p.position.x=-.24f*(n%2 ? 1-reach : reach);
        }
        int busy=(n>0 && u<.16f) || u>=.30f;
        enum SwingPhase phase=busy ? (n%2 ? swing_phase(2,5,50) : swing_phase(ACTION_SWING,0xac,-1))
                                  : swing_phase(2,5,-1);
        int press=swing_input(&s,kind,&p,center.orientation,dt,phase,0);
        if (press && !down) {
            assert(!busy && n==events && (n==0 || u<.16f+dt));
            events++;
        }
        down=press;
    }
    assert(events==4 && !down);

    // Expire an early gesture. A hit reaction, tracking loss or a
    // map command must also discard it even if the attack ends soon.
    for (int mode=0;mode<4;mode++) {
        s=(Swing){0};
        p=center;
        int queued=0;
        for (int i=0;i<hz;i++) {
            float t=i*dt;
            p.position.z=-fmaxf(0,fminf(.24f,(t-.15f)*(punch_item(kind) ? 1.6f : 3.7f)));
            int cancel=t>=.30f && t<.35f;
            enum SwingPhase phase=t<(mode ? .35f : .60f) ? SWING_RECOVERY : SWING_READY;
            if (cancel && mode==1) phase=SWING_BLOCKED;
            assert(!swing_input(&s,kind,cancel && mode==2 ? NULL : &p,center.orientation,
                                dt,phase,cancel && mode==3));
            if (s.pending>0) queued=1;
        }
        assert(queued && s.pending==0);
    }
}

static void swing_combo_timing_test(float offset) {
    // Replay the Quest's 72 Hz series. Each clip starts on release,
    // so time spent holding the virtual trigger adds up over the combo.
    Swing s={0};
    int down=0, attacks=0, ready=0;
    for (int i=-12;i<225;i++) {
        float t=(i-offset)/72.f;
        int n=t<0 ? 0 : (int)(t/.78f);
        float u=fmaxf(0,fminf(1,(t-n*.78f)/.13f));
        XrPosef p=yaw_origin(center,.6632251f*(n%2 ? 1-u : u));
        float reach=fminf(1,2*u);
        p.position.x=-.24f*(n%2 ? 1-reach : reach);
        enum SwingPhase phase=i<ready ? SWING_RECOVERY : SWING_READY;
        int press=swing_input(&s,ITEM_BAT,&p,center.orientation,1.f/72,phase,0);
        if (down && !press) {
            assert(phase==SWING_READY);
            ready=i+(attacks==0 ? 54 : 60);
            attacks++;
        }
        down=press;
    }
    assert(attacks==4);
}

static void swing_travel_tests(int hz) {
    float dt=1.f/hz;
    Swing s={0};
    XrPosef p=center;
    int down=0, events=0;
    // A wrist turn must not cancel real hand travel.
    for (int i=0;i<hz;i++) {
        float x=fminf(.24f,fmaxf(0,3.7f*(i*dt-.15f)));
        p=yaw_origin(center,asinf(x/.32f));
        p.position.x=x;
        int press=swing_input(&s,ITEM_BLADE,&p,center.orientation,dt,SWING_READY,0);
        events+=press&&!down;
        down=press;
    }
    assert(events==1);
    // A lunge with the weapon fixed relative to the head must not
    // start an attack, even at full swing speed.
    s=(Swing){0};
    for (int i=0;i<hz;++i) {
        XrPosef view=center;
        view.position.x=fminf(.32f,fmaxf(0,4.f*(i*dt-.15f)));
        p=view;
        p.position.z-=.4f;
        assert(!swing_hands(&s,ITEM_BAT,NULL,&p,view,dt,SWING_READY,0));
    }
    // A single continuous sweep cannot retrigger as the cooldown ends.
    s=(Swing){0};
    p=center;
    events=0;
    for (int i=0;i<hz;i++) {
        if (i>hz/8) p.position.x+=3.7f*dt;
        int press=swing_input(&s,ITEM_BAT,&p,center.orientation,dt,SWING_READY,0);
        events+=press&&!down;
        down=press;
    }
    assert(events==1);
    // No pause at a direction change. Rearm even if both strokes
    // stay above the quiet threshold for their entire duration.
    s=(Swing){0};
    p=center;
    events=0;
    for (int i=0;i<hz;i++) {
        if (i>hz/10) p.position.x+=(i<hz/2 ? 3.7f : -3.7f)*dt;
        int press=swing_input(&s,ITEM_BAT,&p,center.orientation,dt,SWING_READY,0);
        events+=press&&!down;
        down=press;
    }
    assert(events==2);
    // Small rapid oscillations, an isolated jump and slow motion.
    s=(Swing){0};
    p=center;
    for (int i=0;i<2*hz;i++) {
        if (i>hz/8 && i<hz/2) p.position.x=(i%2 ? .02f : -.02f);
        else if (i==hz) p.position.x+=.09f;
        else if (i>hz+hz/4) p.position.x+=.95f*dt;
        assert(!swing_input(&s,ITEM_BLADE,&p,center.orientation,dt,SWING_READY,0));
    }
}

static void incidental_motion_tests(int hz, int kind) {
    float dt=1.f/hz;
    // Short flick, slower reach and a small wrist adjustment. None
    // should start an attack or queue one as the last attack finishes.
    for (int motion=0;motion<8;motion++) for (int busy=0;busy<2;busy++) {
        Swing s={0};
        for (int i=0;i<hz;i++) {
            float t=fmaxf(0,i*dt-.2f);
            XrPosef p=center;
            if (motion==0) p.position.x=fminf(.08f,2.f*t);
            if (motion==1) p.position.x=fminf(.20f,1.30f*t);
            if (motion==2) p=yaw_origin(center,fminf(.25f,6.f*t));
            if (motion==3 || motion==4) {
                p=yaw_origin(center,.6632251f*fminf(1,t/.13f));
                p.position.x=motion==3 ? -fminf(.24f,.4f*t) : -fminf(.124f,5.f*t);
            }
            if (motion==5) p.position.x=.12f*fabsf(sinf(t*45.f));
            if (motion==6) p.position.x=fminf(.24f,2.45f*t);
            if (motion==7) p.position.x=fminf(.24f,1.45f*t+fminf(.055f,2.2f*fmaxf(0,t-.04f)));
            enum SwingPhase phase=busy && t<.17f ? SWING_RECOVERY : SWING_READY;
            assert(!swing_input(&s,kind,&p,center.orientation,dt,phase,0));
            assert(s.pending==0);
        }
    }
}

static void swing_threshold_test(int hz, float offset, float length, float duration) {
    float dt=1.f/hz;
    Swing s={0};
    int down=0, events=0;
    for (int i=-8;i<hz/2;i++) {
        float travel=length*fminf(1,fmaxf(0,(i-offset)*dt/duration));
        XrPosef p=center;
        p.position.x=.25f-travel;
        int press=swing_input(&s,ITEM_BAT,&p,center.orientation,dt,SWING_READY,0);
        if (press) assert(travel>=.125f-1.e-6f);
        events+=press&&!down;
        down=press;
    }
    assert(events==1);
}

static void swing_power_tests(int hz) {
    float dt=1.f/hz;
    const int kinds[]={ITEM_BAT,ITEM_BLADE,ITEM_FISTS,ITEM_KNUCKLES};
    for (unsigned k=0;k<4;k++) for (int queued=0;queued<2;queued++) {
        int kind=kinds[k];
        for (int n=0;n<3;n++) {
            Swing s={0};
            float speed=punch_item(kind) ? (float[]){1.4f,2.4f,4.f}[n] :
                                          (float[]){2.7f,3.5f,5.f}[n];
            // Walk forward during the test. Only the outward motion
            // relative to the head should count, even after retracting.
            for (int i=-5;i<.29f*hz;i++) {
                float t=i*dt;
                XrPosef head=center,p=center;
                head.position.z=-t*.7f;
                p.position.z=head.position.z-speed*fmaxf(0,fminf(t,.24f-t));
                swing_hands(&s,kind,NULL,&p,head,dt,queued && t<.14f ? SWING_RECOVERY : SWING_READY,0);
            }
            assert(s.strike.finished && fabsf(s.strike.speed-speed)<.001f);
            float power=strike_power(kind,s.strike.speed);
            if (!n) assert(power>=1 && power<1.05f);
            if (n==1) assert(fabsf(power-1.5f)<.001f);
            if (n==2) assert(power==2);
        }
    }
}

static void direct_strikes(int hz) {
    const int kinds[]={ITEM_BAT,ITEM_BLADE,ITEM_FISTS,ITEM_KNUCKLES};
    for (int k=0;k<4;++k) {
        int kind=kinds[k], fist=punch_item(kind);
        Swing s={.kind=kind,.direct=1};
        int attacks=0;
        // Repeat two gestures during a long animation recovery. Each
        // starts as soon as the hand crosses the distance threshold.
        for (int i=-6;i<hz;++i) {
            float t=i/(float)hz;
            int second=t>=.5f;
            float u=t-.5f*second;
            float travel=fmaxf(0,fminf(.32f,5.f*u));
            XrPosef p=center;
            if (fist) p.position.z=-fminf(travel,fmaxf(0,2.f*(.36f-u)));
            else p.position.x=second ? .32f-travel : travel;
            if (swing_hands(&s,kind,NULL,&p,center,1.f/hz,SWING_RECOVERY,0)) {
                assert(attacks++==second && u<.09f);
                if (!second && hz>=60) assert(strike_power(kind,s.strike.speed)==2);
            }
            assert(!s.pulse && !s.pending);
        }
        assert(attacks==2);
    }
}

static void motion_tests(void) {
    // A single 8 m/s sample between rest frames cannot give a bat
    // charged damage, even inside an already recognised strike.
    Stroke spike={.count=6};
    for (int i=0;i<6;i++) spike.steps[i].dt=.01f;
    spike.steps[2].delta[0]=.08f;
    assert(strike_power(ITEM_BAT,stroke_speed(&spike,6,0))==1);
    // At 80 Hz a single 14 cm jump falls just below the tracking
    // speed cutoff. Small movements on either side cannot make it a jab.
    for (int i=0;i<2;++i) {
        Swing jump={0};
        float z[]={0,0,.013f,.153f,.166f};
        for (int j=0;j<5;++j) {
            XrPosef p=center;
            p.position.z=-z[j];
            assert(!swing_input(&jump,i ? ITEM_FISTS : ITEM_KNUCKLES,&p,center.orientation,
                                .0125f,SWING_READY,0));
        }
    }
    // Vary where the gesture starts between two tracking samples.
    for (int i=0;i<10;i++) swing_combo_timing_test(i*.1f);
    assert(swing_phase(ACTION_THROW,0xa3,10)==SWING_BLOCKED);
    assert(swing_phase(ACTION_SWING,0xac,-1)==SWING_RECOVERY);
    assert(swing_phase(ACTION_SWING,0x67,-1)==SWING_BLOCKED);
    assert(swing_phase(2,5,0)==SWING_RECOVERY);
    assert(swing_phase(9,1,-1)==SWING_READY);
    // At 72 Hz one slow frame must not split an otherwise short
    // gesture into two displacements too small to recognise.
    const float travel[]={0,0,.056f,.112f,.114f,.164f,.235f};
    XrPosef hand=center;
    Swing stroke={0};
    for (int i=0;i<7;i++) {
        hand.position.x=travel[i];
        assert(swing_input(&stroke,ITEM_BAT,&hand,center.orientation,1.f/72,SWING_READY,0)==(i>=5));
    }
    // Test the input edge, not the length of the emulated button press.
    const int rates[]={36,45,60,72,80,90,120};
    for (unsigned rate=0;rate<sizeof rates/sizeof rates[0];rate++) {
        int hz=rates[rate];
        swing_power_tests(hz);
        direct_strikes(hz);
        for (int i=0;i<10;i++) {
            swing_threshold_test(hz,i*.1f,.24f,.065f);
            swing_threshold_test(hz,i*.1f,.24f,.075f);
            // At 36/45 Hz a 30 ms flick spans fewer than two full
            // samples and can't reliably be distinguished from a jump.
            if (hz>=60) swing_threshold_test(hz,i*.1f,.125f,.030f);
        }
        incidental_motion_tests(hz,ITEM_BAT);
        incidental_motion_tests(hz,ITEM_BLADE);
        punch_tests(hz,ITEM_KNUCKLES);
        punch_tests(hz,ITEM_FISTS);
        bare_hand_tests(hz);
        swing_series_tests(hz,ITEM_FISTS);
        swing_series_tests(hz,ITEM_KNUCKLES);
        swing_series_tests(hz,ITEM_BLADE);
        swing_series_tests(hz,ITEM_BAT);
        swing_travel_tests(hz);
        Swing s = {0};
        float dt=1.f/hz;
        int down=0, events=0;
        XrPosef p=center;
        for (int i=0;i<2*hz;i++) {
            float t=i*dt;
            p=yaw_origin(center, fminf(1.f,fmaxf(0,(t-.2f)*10.f)));
            if (t>.5f) p=yaw_origin(center, fmaxf(0,1.f-(t-.5f)*10.f));
            int press=swing_input(&s,ITEM_BAT,&p,center.orientation,dt,t>.39f && t<1.f,0);
            events+=press&&!down;
            down=press;
        }
        assert(events==0 && !down && !s.strike.speed); // Rotation in place.
        for (int i=0;i<hz/10;i++) {
            p.position.x+=3.7f*dt;
            if (swing_input(&s,ITEM_BAT,&p,center.orientation,dt,0,0)) break;
        }
        assert(s.strike.speed);
        assert(!swing_input(&s,ITEM_BAT,&p,center.orientation,.11f,1,0) && !s.strike.speed);
        assert(!swing_input(&s,ITEM_BAT,NULL,center.orientation,dt,1,0) && !s.strike.speed);
        assert(!swing_input(&s,ITEM_BAT,&p,center.orientation,dt,1,0) && !s.strike.speed);
        assert(!swing_input(&s,ITEM_BAT,&p,center.orientation,dt,0,0) && !s.strike.speed);
        for (int i=0;i<hz;i++) {
            p.position.x+=.25f*dt;
            assert(!swing_input(&s,ITEM_BAT,&p,center.orientation,dt,0,0));
        }
        assert(!swing_input(&s,ITEM_BAT,NULL,center.orientation,dt,0,0));
        p.position.x=-.4f;
        assert(!swing_input(&s,ITEM_BAT,&p,center.orientation,dt,0,0));
        for (int i=0;i<hz;i++) {
            p.position.x+=3.7f*dt;
            assert(!swing_input(&s,ITEM_BAT,&p,center.orientation,dt,0,1));
        }
    }
    const float actor[16]={1,0,0,0,0,1,0,0,0,0,1,0,2,4,6,1};
    float native[16]={0}, pose[16];
    native[12]=2.60f; native[13]=5.62f; native[14]=5.50f;
    memcpy(pose,actor,sizeof pose);
    throw_arc(pose,actor,native,0);
    for (int i=0;i<16;i++) equal(pose[i],actor[i]);
    throw_arc(pose,actor,native,1);
    assert(pose[12]<actor[12] && pose[13]>actor[13] && pose[14]<actor[14]);
    equal(dot3(pose+4,pose+8),0);
    equal(dot3(pose+4,pose+4),1);
    native[14]=6.55f;
    memcpy(pose,actor,sizeof pose);
    throw_arc(pose,actor,native,1);
    assert(pose[14]>actor[14]+.15f);
}

static void gunner_tests(void) {
    // A truck on a grade. The actor's (0,0,-1) heading is truck-local.
    const float truck[16] = {0,0,-1,0, -.6f,.8f,0,0, .8f,.6f,0,0, 10,20,30,1};
    const float stock[16] = {0,0,1,0, 0,1,0,0, -1,0,0,0, 9,21,30,1};
    float camera[16];
    memcpy(camera,stock,sizeof camera);
    gunner_view(camera,truck,0);
    equal(dot3(camera,truck),-1);
    equal(dot3(camera+4,truck+4),1);
    equal(dot3(camera+8,truck+8),-1);
    for (int i=12;i<16;i++) equal(camera[i],stock[i]);
    float aim[16];
    XrPosef hand = {.orientation.w=1,.position={.19f,-.16f,-.38f}};
    tracked_camera(aim,camera,center,hand);
    equal(aim[12],9+.16f*.6f-.38f*.8f);
    equal(aim[13],21-.16f*.8f-.38f*.6f);
    equal(aim[14],30.19f);

    // Preserve the native line of fire at every stick angle. In particular,
    // looking down must not push the third-person camera through the roof.
    for (int pitch=-75; pitch<=75; pitch+=15) for (int yaw=-180; yaw<=180; yaw+=15) {
        float a=pitch*.017453293f,b=yaw*.017453293f,offset[3];
        memcpy(camera,stock,sizeof camera);
        for (int i=0;i<3;i++)
            camera[8+i]=sinf(a)*truck[4+i]+cosf(a)*(sinf(b)*truck[i]-cosf(b)*truck[8+i]);
        float forward[3];
        memcpy(forward,camera+8,sizeof forward);
        gunner_view(camera,truck,1);
        for (int i=0;i<3;i++) offset[i]=stock[12+i]-camera[12+i];
        float back=dot3(offset,forward);
        assert(back>0 && back<=1.00001f);
        if (!pitch && !yaw) equal(back,1);
        assert(fabsf(dot3(offset,truck))<=.70001f);
        assert(fabsf(dot3(offset,truck+4))<=.24001f);
        for (int i=0;i<3;i++) {
            equal(camera[8+i],forward[i]);
            equal(offset[i],back*forward[i]);
        }
    }
}

static void vehicle_view_tests(void) {
    for (int third=0; third<=1; ++third) {
        assert(player_view(8,1,1,1,third,0xf6) == SEATED);
        assert(player_view(8,1,1,0,third,0xf6) == NATIVE_VIEW);
        assert(player_view(7,1,1,1,third,0) == THROUGH_DOOR);
        assert(player_view(7,0,1,1,third,0) == THROUGH_DOOR);
        assert(player_view(1,0,0,1,third,1) == (third ? NATIVE_VIEW : WALKING));
        assert(player_view(1,0,0,0,third,2) == (third ? NATIVE_VIEW : WALKING));
        assert(player_view(SCOPE_VIEW,0,0,0,third,2) == WALKING);
        assert(player_view(17,0,0,1,third,0x132) == NATIVE_VIEW);

        // Both actors use walk mode without an attached car. The first
        // two clips pull an occupant out, the rest are the occupant's.
        for (unsigned clip=0x132; clip<=0x13b; ++clip)
            assert(player_view(1,0,0,1,third,clip) == THROUGH_DOOR);
        assert(player_view(1,0,0,0,third,0x4132) == THROUGH_DOOR);
        assert(player_view(1,0,0,1,third,0xf5) == THROUGH_DOOR);
        assert(player_view(1,0,0,1,third,0x12f) == THROUGH_DOOR);
        assert(player_view(8,1,1,1,third,0x130) == THROUGH_DOOR);
        assert(player_view(8,1,1,1,third,0x131) == THROUGH_DOOR);
        assert(player_view(1,0,0,1,third,0x140) == THROUGH_DOOR);
    }
    // Seated poses, steering, shooting, dodging and climbing stay playable.
    for (unsigned clip=0xf6; clip<=0x109; ++clip)
        assert(player_view(8,1,1,1,0,clip) == SEATED);
    assert(player_view(1,0,0,1,0,0x142) == WALKING);
    assert(player_view(1,0,0,1,0,0x68) == WALKING);
}

static void crouch_tests(void) {
    CrouchView view;
    const float actor[16] = { [9]=.2f, [12]=4, [13]=5, [14]=6 };
    float camera[16] = { [8]=1 };
    for (int step=8; step<=20; step+=2) {
        view = (CrouchView){0};
        float last = walking_height(&view, 1, 0, 0);
        equal(last, 1.68f);
        for (int ms=step; ms<=260; ms+=step) {
            float h = walking_height(&view, 1, ms, 1);
            assert(h <= last && h >= 1.03f - .00001f);
            equal(walking_height(&view, 1, ms, 0), h);
            walking_view(camera, actor, h, 0);
            equal(camera[12], 4.12f);
            equal(camera[13], 5+h);
            equal(camera[14], 6);
            last = h;
        }
        equal(last, 1.03f);
        for (int ms=260+step; ms<=520; ms+=step) {
            float h = walking_height(&view, 1, ms, 0);
            assert(h >= last && h <= 1.68f);
            last = h;
        }
        equal(last, 1.68f);
    }
    // Reverse midway, then enter a different model already crouched.
    equal(walking_height(&view, 1, 600, 0), 1.68f);
    equal(walking_height(&view, 1, 720, 1), 1.355f);
    equal(walking_height(&view, 1, 840, 0), 1.68f);
    equal(walking_height(&view, 2, 850, 1), 1.03f);
}

int main(void) {
    crouch_tests();
    gunner_tests();
    vehicle_view_tests();
    motion_tests();
    glass_tests();
    sprite_tests();
    scope_tests();
    flare_tests();
    cockpit_tests();
    hud_tests();
    XrView asymmetric[2] = {{.fov={-.96f,.76f,.87f,-.85f}},
                            {.fov={-.77f,.94f,.88f,-.83f}}};
    equal(visibility_fov(asymmetric),1.98f);
    asymmetric[1].fov.angleDown=-1.01f;
    equal(visibility_fov(asymmetric),2.08f);
    // A recentered headset must leave the original camera exactly in place.
    const float world[16] = {0,0,-1,0, 0,1,0,0, 1,0,0,0, 4,5,6,1};
    float camera[16];
    XrPosef start = {{0,sinf(.6f),0,cosf(.6f)}, {2,1,3}};
    tracked_camera(camera, world, start, start);
    for (int i=0; i<16; ++i) equal(camera[i], world[i]);

    XrPosef moved = {{0,sqrtf(.5f),0,sqrtf(.5f)}, {.25f,.1f,-.5f}};
    tracked_camera(camera, world, center, moved);
    equal(camera[12], 4.5f);
    equal(camera[13], 5.1f);
    equal(camera[14], 5.75f);
    // A left turn relative to the camera above must look down world +Z.
    equal(camera[8], 0);
    equal(camera[10], 1);

    // Seat position comes from the player, not the centre of the car.
    const float actor[16] = {0,0,-1,0, 0,1,0,0, 1,0,0,0, 4,5,6.35f,1};
    seated_view(camera, world, actor, .9f, 0);
    equal(camera[12],4.025f);
    equal(camera[13],6.54f);
    equal(camera[14],6.35f);
    assert(!rear_glance(camera,world));
    equal(driver_near(camera,camera+12),.155f);
    float seat[3];
    memcpy(seat,camera+12,sizeof seat);
    for(int j=0;j<3;j++) camera[12+j]+=.26f*camera[j]-.10f*camera[8+j];
    assert(!rear_glance(camera,world));
    equal(driver_near(camera,seat),.255f);
    assert(car_glance(0,0)==0);
    seated_view(camera, world, actor, .9f, car_glance(1,0));
    equal(camera[10],1);
    assert(rear_glance(camera,world));
    seated_view(camera, world, actor, .9f, car_glance(0,1));
    equal(camera[10],-1);
    seated_view(camera, world, actor, .9f, car_glance(0x3f800000,0x3f800000));
    for (int i=0;i<3;i++) {
        equal(camera[i],-world[i]);
        equal(camera[4+i],world[4+i]);
        equal(camera[8+i],-world[8+i]);
        equal(camera[12+i],seat[i]);
    }
    assert(rear_glance(camera,world));
    DoorView door = {0};
    memcpy(camera, world, sizeof camera);
    // Pulling the driver out and immediately getting in is one exterior shot.
    door_view(&door,player_view(1,0,0,1,0,0x132),100,camera);
    memcpy(camera, actor, sizeof camera);
    door_view(&door,player_view(7,0,1,1,0,0x10f),800,camera);
    assert(door.exterior && !memcmp(camera,world,sizeof camera));
    door_view(&door,SEATED,1200,camera);
    assert(door.exterior && !door.opacity);
    door_view(&door,SEATED,1275,camera);
    equal(door.opacity,.5f);
    door_view(&door,SEATED,1350,camera);
    assert(!door.exterior && door.opacity == 1);
    door_view(&door,SEATED,1600,camera);
    assert(!door.active && !door.opacity);
    // A forced exit has no door mode and ends on foot.
    door_view(&door,player_view(1,0,0,1,0,0x134),1700,camera);
    assert(door.exterior && !door.opacity);
    door_view(&door,player_view(1,0,0,1,0,1),1850,camera);
    assert(!door.exterior && door.opacity == 1);
    door_view(&door,WALKING,1975,camera);
    equal(door.opacity,.5f);
    door_view(&door,NATIVE_VIEW,2000,camera);
    assert(!door.active && !door.opacity);
    float direction[] = {0,0,1};
    float yaw = head_yaw(center, moved, 0.f);
    turn_player(direction, yaw);
    equal(direction[0],-1.f);
    equal(direction[2],0.f);
    face_player(camera, direction);
    equal(camera[8],-1.f);
    equal(camera[0],0.f);
    float delta[4][3];
    relative_pose(moved, yaw_origin(center, -yaw), delta);
    equal(delta[2][0],0.f);
    equal(delta[2][2],1.f);
    turn_player(direction, -yaw);
    equal(direction[2],1.f);

    float v[] = {0,0,5};
    walk_velocity(v,direction,.3f,-.4f);
    equal(v[0],1.5f); equal(v[2],2.f);
    turn_player(direction, .7853981634f);
    equal(direction[0],sqrtf(.5f)); equal(direction[2],sqrtf(.5f));
    turn_player(direction,-.7853981634f);
    equal(direction[0],0); equal(direction[2],1);
    float glass[16];
    CabinGlass untagged = {.chassis=world,.open=always_open_cabin("BUGATTI")};
    memcpy(glass,world,sizeof glass);
    glass[13]+=1.25f;
    equal(glass_opacity(&untagged,glass),.5f);
    glass[14]+=2.f;
    equal(glass_opacity(&untagged,glass),1.f);
    assert(!cabin_window(&untagged,world));

    float item[16], end[16], held[16];
    memcpy(item, world, sizeof item);
    memcpy(end, world, sizeof end);
    end[12]+=.5f; end[13]+=.08f;
    equal(held_pose(held,camera,item,end),.5f);
    for (int i=0; i<3; i++) {
        equal(held[12+i]+held[4+i]*.08f+held[8+i]*.5f,camera[12+i]+.5f*camera[8+i]);
    }
    XrPosef rightHand = {{.1f,0,0,sqrtf(.99f)}, {.22f,-.18f,-.32f}};
    float still[16], turned[16], forward[] = {1,0,0};
    face_player(camera,forward);
    walking_view(camera,actor,1.68f,0);
    tracked_camera(still,camera,center,rightHand);
    turn_player(forward,1.8f);
    face_player(camera,forward);
    walking_view(camera,actor,1.68f,1.8f);
    tracked_camera(turned,camera,yaw_origin(center,-1.8f),rightHand);
    for(int i=0;i<16;++i) equal(turned[i],still[i]);

    const float proj[16] = {[10]=10.f/9.f, [11]=1.f, [14]=-10.f/9.f};
    XrView eye = {.pose=center, .fov={atanf(-1.2f),atanf(.8f),atanf(.9f),atanf(-.7f)}};
    float m[16];
    eye_projection(m, center, &eye, proj);
    equal(ndc(m,-1.2f,0,1,0), -1);
    equal(ndc(m,.8f,0,1,0), 1);
    equal(ndc(m,0,.9f,1,1), 1);
    equal(ndc(m,0,-.7f,1,1), -1);
    equal(ndc(m,0,0,1,2), -1);
    equal(ndc(m,0,0,10,2), 1);

    // A 64 mm IPD projects to a larger disparity for a closer object.
    eye.pose.position.x = -.032f;
    eye_projection(m, center, &eye, proj);
    float left = ndc(m,0,0,2,0), farLeft = ndc(m,0,0,8,0);
    eye.pose.position.x = .032f;
    eye_projection(m, center, &eye, proj);
    equal(left-ndc(m,0,0,2,0), .032f);
    equal(farLeft-ndc(m,0,0,8,0), .008f);

    // Both eyes must converge 10 m along the Touch axis, regardless of
    // the weapon's reach or the surface behind the sight.
    float l[2], r[2];
    eye.pose.position.x = -.032f;
    assert(reticle_center(l,center,&eye));
    eye.pose.position.x = .032f;
    assert(reticle_center(r,center,&eye));
    equal(l[0]-r[0],.064f/10);
    equal(l[1],r[1]);
    XrPosef pointer = center;
    pointer.position.x = .25f;
    pointer.position.y = .1f;
    assert(reticle_center(l,pointer,&eye));
    equal(l[0]-r[0],.25f/10);
    equal(l[1]-r[1],.1f/8);
    eye.pose = yaw_origin(center,.3f);
    assert(reticle_center(r,pointer,&eye));
    assert(r[0] > l[0]);
    pointer = yaw_origin(center,3.14159265f);
    assert(!reticle_center(l,pointer,&eye));

    // Independently project the barrel axis from different muzzle positions
    // with an offset and pitched controller and asymmetric frusta.
    const float barrels[] = {.12f, .3f, .75f};
    float gun[16];
    const float unit[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    tracked_camera(gun,unit,center,rightHand);
    for (int side=-1; side<=1; side+=2) {
        eye.pose.position.x=side*.031f;
        eye_projection(m,center,&eye,proj);
        assert(reticle_center(l,rightHand,&eye));
        for (unsigned k=0; k<sizeof barrels/sizeof barrels[0]; ++k) {
            float barrel=barrels[k], point[3];
            memcpy(end,unit,sizeof end);
            end[12]=.02f; end[13]=.08f; end[14]=barrel;
            held_pose(held,gun,unit,end);
            for (int i=0;i<3;i++) {
                float muzzle=held[12+i]+end[12]*held[i]+end[13]*held[4+i]+barrel*held[8+i];
                point[i]=muzzle+(10.f-barrel)*held[8+i];
            }
            for (int i=0;i<2;i++) equal(l[i],ndc(m,point[0],point[1],point[2],i));
        }
    }
    // The game traces the camera forward to pick a point and shoots
    // from the muzzle to it. Every point picked should project onto the
    // fixed marker from the centre eye, even for an off-axis gun.
    eye.pose = center;
    eye_projection(m,center,&eye,proj);
    assert(reticle_center(l,rightHand,&eye));
    for (unsigned k=0; k<sizeof barrels/sizeof barrels[0]; ++k) {
        float aim[16], delta[3];
        memcpy(aim,gun,sizeof aim);
        reticle_camera(aim,unit+12,barrels[k]);
        for (int i=0;i<3;i++) {
            delta[i]=aim[12+i]-gun[12+i];
            for (int j=0;j<3;j++) equal(dot3(aim+4*i,aim+4*j),i==j);
        }
        equal(dot3(delta,gun+8),barrels[k]);
        const float distances[]={.1f,1.f,3.f,20.f,80.f};
        for (unsigned j=0; j<sizeof distances/sizeof distances[0]; ++j) {
            float target[3];
            for (int i=0;i<3;i++) target[i]=aim[12+i]+distances[j]*aim[8+i];
            for (int i=0;i<2;i++) equal(l[i],ndc(m,target[0],target[1],target[2],i));
        }
    }
    // A world-horizontal edge through the sight stays parallel to its
    // horizontal stroke, even with eye roll and different X/Y FOVs.
    float up[2];
    for (int degrees=-60; degrees<=60; degrees+=15) {
        float half=degrees*.008726646f;
        eye.pose.orientation=(XrQuaternionf){0,0,sinf(half),cosf(half)};
        reticle_up(up,center,&eye);
        equal(up[0]*up[0]+up[1]*up[1],1.f);
        eye_projection(m,center,&eye,proj);
        float dx=ndc(m,1,0,5,0)-ndc(m,-1,0,5,0);
        float dy=ndc(m,1,0,5,1)-ndc(m,-1,0,5,1);
        equal(dx*up[0]+dy*up[1],0.f);
        // Rolling the controller alone cannot shift the point of aim.
        pointer=center;
        pointer.orientation=eye.pose.orientation;
        assert(reticle_center(l,pointer,&eye));
        assert(reticle_center(r,center,&eye));
        equal(l[0],r[0]); equal(l[1],r[1]);
    }
    eye.pose.orientation=(XrQuaternionf){sqrtf(.5f),0,0,sqrtf(.5f)};
    reticle_up(up,center,&eye);
    equal(up[0],0); equal(up[1],1);
    reticle_up(up,eye.pose,&eye);
    equal(up[0],0); equal(up[1],1);
    puts("Quest camera and eye projection checks passed");
}
