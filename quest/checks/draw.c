// Check draw-to-draw depth state without a GL context or game files.
#include <assert.h>
#include "d3d8_draw.c"

fam_device g_dev;
static GLboolean write_depth, test_depth;
static GLenum comparison;
static float opacity;

float quest_glass_opacity(const float world[16]) {
    return world[12] == 0.f ? .12f : 1.f;
}
static void uniform(GLint loc, GLfloat value) { assert(loc == 3); opacity = value; }
static void enable(GLenum cap) { if (cap == GL_DEPTH_TEST) test_depth = GL_TRUE; }
static void disable(GLenum cap) { if (cap == GL_DEPTH_TEST) test_depth = GL_FALSE; }
static void depth_func(GLenum func) { comparison = func; }
static void depth_mask(GLboolean mask) { write_depth = mask; }
static void color_mask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {}
static void stencil_mask(GLuint mask) {}
static void blend_func(GLenum src, GLenum dst) {}
static void blend_equation(GLenum op) {}

int main(void) {
    fam_glUniform1f = uniform;
    fam_glEnable = enable;
    fam_glDisable = disable;
    fam_glDepthFunc = depth_func;
    fam_glDepthMask = depth_mask;
    fam_glColorMask = color_mask;
    fam_glStencilMask = stencil_mask;
    fam_glBlendFunc = blend_func;
    fam_glBlendEquation = blend_equation;
    g_dev.rs[D3DRS_ZENABLE] = g_dev.rs[D3DRS_ZWRITEENABLE] = 1;
    g_dev.rs[D3DRS_ZFUNC] = D3DCMP_LESS;
    g_dev.rs[D3DRS_CULLMODE] = D3DCULL_NONE;
    g_dev.rs[D3DRS_ALPHABLENDENABLE] = 1;
    g_dev.rs[D3DRS_SRCBLEND] = D3DBLEND_SRCALPHA;
    g_dev.rs[D3DRS_DESTBLEND] = D3DBLEND_INVSRCALPHA;
    prog window = {.u_glass_opacity = 3}, other = {.u_glass_opacity = -1};

    // The windshield precedes the railings in the bridge's alpha pass.
    apply_quest_render_state(&window, 0, FAM_DIRTY_RS);
    assert(opacity == .12f && test_depth && !write_depth);
    assert(g_dev.rs[D3DRS_ZWRITEENABLE] == 1);
    apply_quest_render_state(&other, 0, FAM_DIRTY_TSS);
    assert(test_depth && write_depth);

    // Reuse the cached window shader for our car and a passing car.
    apply_quest_render_state(&window, 0, 0);
    assert(!write_depth);
    g_dev.xf[D3DTS_WORLD][12] = 5.f;
    apply_quest_render_state(&window, 0, FAM_DIRTY_XF);
    assert(opacity == 1.f && write_depth);
    g_dev.xf[D3DTS_WORLD][12] = 0.f;
    apply_quest_render_state(&window, 0, FAM_DIRTY_XF);
    assert(!write_depth);

    // Both suppress writes, but only the dashboard forces LEQUAL.
    apply_quest_render_state(&other, DASH_RADAR, 0);
    assert(test_depth && !write_depth && comparison == GL_LEQUAL);
    apply_quest_render_state(&window, 0, 0);
    assert(test_depth && !write_depth && comparison == GL_LESS);
    g_dev.rs[D3DRS_ZWRITEENABLE] = 0;
    apply_quest_render_state(&other, 0, FAM_DIRTY_RS);
    assert(!write_depth);
    g_dev.rs[D3DRS_ZWRITEENABLE] = 1;
    g_dev.rs[D3DRS_ALPHABLENDENABLE] = 0;
    apply_quest_render_state(&window, 0, FAM_DIRTY_RS);
    assert(opacity == 1.f && write_depth);
    puts("Quest glass and dashboard depth checks passed");
}
