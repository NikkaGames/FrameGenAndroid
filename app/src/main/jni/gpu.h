#pragma once
#include "timing.h"
#include <android/asset_manager.h>
#include <android/surface_texture.h>
#include <GLES2/gl2.h>
#include <cstdint>
#include <memory>

GLuint load_gl(AAssetManager* assets, const char* vertex, const char* frag);
class Hints;
struct NpuUse;

class Gpu {
public:
    Gpu(AAssetManager* assets, ASurfaceTexture* source, int width, int height, int fps = 60, bool npu = true);
    ~Gpu();
    void reset();
    void set_npu(AAssetManager* assets, bool enabled);
    NpuUse npu_use() const;
    int64_t latch();
    void copy_to(int slot, bool blend = true);
    void probe(int64_t frame, bool near = false, bool grid = false, bool wide = true, bool slow = false);
    int64_t poll(int64_t* jump = nullptr, int64_t* pause = nullptr, int* extra = nullptr);
    void coarse(int older, int newer);
    void fine(int older, int newer);
    void motion(int older, int newer);
    void prepare(const Sample& pair, bool split);
    bool finish(const Sample& pair);
    void draw(int older, int newer, float phase, int out_w, int out_h, bool reuse = false);

private:
    struct Search;
    std::unique_ptr<Search> candidates, fine_pick;
    struct Pins;
    std::unique_ptr<Pins> pins;
    struct ZeroFlow;
    std::unique_ptr<ZeroFlow> zero_flow;
    struct Scene;
    std::unique_ptr<Scene> scene_test;
    struct Flat;
    std::unique_ptr<Flat> flat;
    std::unique_ptr<Hints> hints;
    bool npu_on = false;
    GLuint seeded = 0;
    GLint seeds_at = -1;
    struct Query;
    std::unique_ptr<Query> query;
    void stride(int64_t frame, bool grid);
    void track(int64_t frame);
    // Motion analysis samples sparsely. Half-size copies keep its reads in cache and filter detail below its grid.
    int analysis(int slot) const { return halved ? halves + slot : slot; }
    void shrink(int slot) const;
    void view_map(int older, int newer);
    void bind_pair(int older, int newer, GLenum unit = GL_TEXTURE0) const;
    void min_pass(int input, int output, int side, int out);
    bool pick_pan(int older, int newer);
    void pan_pass(int older, int newer);
    void regional(int older, int newer);
    void vectors(int older, int newer);
    void exposure(int older, int newer);
    void edges();
    Sample prepared{-1, -1, 0.f};
    enum Stage { empty, pan_done, map_done, vec_done, layer_ok } stage = empty;
    ASurfaceTexture* source;
    int width, height, map_w, map_h, tiles_x, tiles_y, fine_w, fine_h, patch_w, patch_h;
    int small_w, small_h, wide_w, wide_h, seed_w, seed_h, side_w, side_h;
    int matte_w, matte_h, guide_w, guide_h;
    bool halved;
    enum { patch0 = Timing::slots, small0 = 2 * Timing::slots, rows = 3 * Timing::slots,
           wide_map, field, dense, edge_map, surface, seeds, paths, detail, scene, last_pan, evidence,
           region, last_reg, matte, last_mat, mixture, sites, view, coeff, pose, last_pose, arc_map, guide, costs, groups, rough,
           pan_map, thumb0, thumb1, anchor, trackrow, track0, halves = track0 + Timing::slots,
           external = halves + Timing::slots };
    GLuint copy, pack, reduce, camera[3], plane, minimum, search, wide, flow, refine, edge, show, blit, front = 0;
    GLuint match = 0, sides = 0, support = 0, object = 0;
    GLuint rank = 0, fit = 0, project = 0, curve = 0;
    GLuint resolve = 0, pan_show = 0;
    GLuint corners = 0, view_row = 0, view_vec = 0;
    GLuint survey = 0, smooth = 0, expose = 0, gather = 0, segment = 0, blend = 0;
    GLint use_mask = -1, phase_at = -1, arc_at = -1, fine_at = -1, guide_on = -1, view_at = -1, mix_pass = -1, pan_at = -1;
    uint64_t sequence = 0, serial[Timing::slots] = {};
    int64_t stamp = 0, stamps[Timing::slots] = {};
    struct History {
        int older = 0;
        uint64_t first = 0, last = 0;
    } history, pending;
    bool has_mask = false, new_mask = false;
    GLuint tex[external + 1] = {}, fbo[external] = {};
    GLint xform, blend_at, scan[3], min_side;
    bool grid_pan = false, mid_ok = false;
    // Captures that were only passed through have no analysis copies yet.
    bool bare[Timing::slots] = {};
};
