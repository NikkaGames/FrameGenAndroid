#pragma once
#include "match.h"
#include <android/asset_manager.h>
#include <memory>
#include <GLES2/gl2.h>

enum class NpuState { off, starting, active, missing };
struct NpuUse {
    NpuState state;
    unsigned pairs;
};

class Hints {
public:
    explicit Hints(AAssetManager* assets);
    ~Hints();
    void reset();
    void copy(int slot, GLuint texture, GLuint blit, bool blend);
    bool find(int older, int newer, match::Motion& motion);
    NpuUse usage() const;
private:
    struct State;
    std::unique_ptr<State> state;
};
