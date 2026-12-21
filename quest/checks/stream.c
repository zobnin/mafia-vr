// Exercise the real upload and snapshot paths without a GLES context.
#include <assert.h>
#include "d3d8_resource.c"
#include "d3d8_draw.c"
#include "d3d8_stream.c"

fam_device g_dev;
fam_draw_stats g_draw_stats;
ptrdiff_t g_mem_base;
uint32_t g_eax, g_esp;
int fam_glt_on = 1;
void fam_glt_frame_end(uint64_t f) {}
void fam_glt_wait_segment(int s, uint64_t f) {}
int fam_config_int(const char *key, int def) { return def; }

static uint8_t guest[256 + 128*1024], gpu[128*1024], ring[3*SEG];
static fam_buffer buffer;
void *fam_com_host(uint32_t obj) { assert(obj == 1); return &buffer; }
static void bind(GLenum target, GLuint id) { assert(id == 7); }
static void update(GLenum target, GLintptr offset, GLsizeiptr size, const void *src) {
    assert(offset >= 0 && offset + size <= sizeof gpu);
    memcpy(gpu + offset, src, size);
}
static void write_byte(unsigned offset) {
    buffer.lock_off = offset;
    buffer.lock_size = 1;
    ++guest[buffer.mem + offset];
    g_esp = 16;
    MEM32(g_esp + 4) = 1;
    b_Unlock();
}

static void rewrites(int kind, GLenum target) {
    buffer = (fam_buffer){.kind=kind, .mem=256, .size=sizeof gpu, .gl=7};
    memset(guest, 0, sizeof guest);
    memset(gpu, 0, sizeof gpu);
    // Repeated visits to a district must not turn its static data into a stream.
    for (int i=0; i<100; ++i) {
        g_dev.frame += 300;
        write_byte(i);
        assert(fam_buffer_gl(&buffer, target) == 7);
        assert(fam_buffer_gl(&buffer, target) == 7);
    }
    // Continuous animation still streams. Touch disjoint ranges while the GL
    // copy is stale, then draw without another Unlock.
    for (int i=0; i<20; ++i) {
        ++g_dev.frame;
        write_byte(i % 2 ? 240 : 8);
        if (i >= 4) assert(!fam_buffer_gl(&buffer, target));
        else fam_buffer_gl(&buffer, target);
    }
    assert(memcmp(gpu, guest + buffer.mem, sizeof gpu));
    g_dev.frame += 4;
    assert(fam_buffer_gl(&buffer, target) == 7);
    assert(!memcmp(gpu, guest + buffer.mem, sizeof gpu));
    uint64_t bytes = g_draw_stats.buf_bytes;
    assert(fam_buffer_gl(&buffer, target) == 7 && g_draw_stats.buf_bytes == bytes);
    // Leave the area while streaming and rewrite before the next draw.
    for (int i=0; i<10; ++i) {
        ++g_dev.frame;
        write_byte(i);
        fam_buffer_gl(&buffer, target);
    }
    assert(!fam_buffer_gl(&buffer, target));
    g_dev.frame += 1000;
    write_byte(91);
    assert(fam_buffer_gl(&buffer, target) == 7);
    assert(!memcmp(gpu, guest + buffer.mem, sizeof gpu));
    buffer.usage = D3DUSAGE_DYNAMIC;
    assert(!fam_buffer_gl(&buffer, target));
}

static void city(void) {
    // A working set larger than a segment, revisited in the same draw order.
    fam_buffer vb[48] = {0};
    for (int i=0; i<48; ++i)
        vb[i] = (fam_buffer){.size=128*1024, .mem=256, .rewrites=4};
    g_dev.base_vertex = 7;
    ++g_dev.frame;
    uint64_t start = R.bytes;
    for (int pass=0; pass<6; ++pass) {
        for (int i=0; i<48; ++i) {
            uint32_t first = pass * 128;
            long v = shared_vertices(&vb[i], 32, first, 128, 36);
            if (v < 0) {
                // The draw falls back to just its own range.
                long off = fam_stream_put(guest+256+(7+first)*32, 128*32, 32);
                assert(off >= 0);
                v = off/32;
            }
            assert(!memcmp(ring+v*32, guest+256+(7+first)*32, 128*32));
        }
    }
    printf("Interleaved city draws: %llu KiB, %llu mid-frame rotations\n",
           (unsigned long long)((R.bytes-start)/1024), (unsigned long long)g_mid_rotations);
    assert(R.bytes-start <= SEG && !g_mid_rotations);
    // Rotating within the frame cannot restore the full-copy allowance.
    fam_stream_frame();
    assert(shared_vertices(&vb[0], 32, 0, 128, 36) < 0);
    ++g_dev.frame;
    long v = shared_vertices(&vb[0], 32, 0, 128, 36);
    assert(v >= 0 && shared_vertices(&vb[0], 32, 2, 126, 36) == v+2);
    ++vb[0].version;
    assert(shared_vertices(&vb[0], 32, 0, 128, 36) > v);
}

int main(void) {
    g_mem_base = (ptrdiff_t)guest;
    fam_glBindBuffer = bind;
    fam_glBufferSubData = update;
    R.on = 1;
    R.map = ring;
    R.end = SEG;
    for (int i=256; i<sizeof guest; ++i) guest[i] = i % 251;
    city();
    rewrites(FAM_RES_VB, GL_ARRAY_BUFFER);
    rewrites(FAM_RES_IB, GL_ELEMENT_ARRAY_BUFFER);
    puts("Quest buffer streaming checks passed");
}
