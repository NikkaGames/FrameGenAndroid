#pragma once
#include <android/asset_manager.h>
#include <memory>
#include <GLES2/gl2.h>

class Hints {
public:
    explicit Hints(AAssetManager* assets);
    ~Hints();
    void reset();
    void copy(int slot, GLuint texture, GLuint blit, bool blend);
    bool use(int older, int newer, GLuint pass, GLint table);
private:
    struct State;
    std::unique_ptr<State> state;
};
