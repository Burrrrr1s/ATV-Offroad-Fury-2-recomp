// ATV Offroad Fury file formats -> ATV Offroad Fury 2 file formats (docs\03-atv-offroad-fury-content.md).
#pragma once
#include "ps2rt.h"
#include <map>
#include <string>
#include <vector>

typedef std::vector<u8> Bytes;
struct G1Model {
    struct Vertex {
        float pos[3], normal[3], uv[2];
        u8 part = 0;
    };
    struct Part { // of a quad; none: one part that does not move
        std::string name;
        float m[16];
        int parent;
    };
    std::vector<Part> parts;
    struct Mesh {
        std::string texture; // without extension
        std::vector<std::vector<Vertex>> strips;
    };
    std::vector<float> sizes;             // screen sizes up to which the levels of detail before the last are used
    std::vector<std::vector<Mesh>> lods;  // coarsest first
    bool loadSlx(const Bytes &b);         // binary strips (track objects)
    bool loadSlt(const Bytes &b);         // text triangles (trees)
    bool loadSlb(const Bytes &b);         // binary strips in moving parts (quads)
    void straighten();                   // ATV Offroad Fury's menu quads stand at an angle and look backwards
    bool asQuad(
        const Bytes &
            like); // parts in the order of one of ATV Offroad Fury 2's quads, with the hand and foot places only it has
    Bytes psg(const std::string &name) const; // meshes without strips are left out
};
Bytes g1Collision(const Bytes &col); // .col; empty: a kind that is not supported (more than one part)
// .ipu or .tga -> .pst with 256 colours and smaller sizes (32-bit pictures of this size do not fit ATV Offroad Fury 2's video memory)
Bytes g1Texture(const Bytes &file);
Bytes g1Picture(int w, int h, const Bytes &rgba); // 32-bit pixels -> .pst with 256 colours, one size
// part (x, y, w, h) of a .tga drawn into (dx, dy, dw, dh) of an otherwise clear picture of pw x ph, as a .pst of one size
Bytes g1Screen(const Bytes &tga, const int (&from)[4], const int (&to)[4], int pw, int ph, bool framed = false);
Bytes g1Shader(const std::string &texture); // .psm for an opaque or cut-out object texture
Bytes g1QuadShader(const std::string &texture,
                   const std::string &dirt); // a quad's: the dirt it collects is a second pass
Bytes g1Dirt(const Bytes &texture); // that dirt, with the holes of the quad's own texture
Bytes g1MenuShader(const std::string &texture); // quad in the menus
Bytes g1QuadPicture(const G1Model &m, const Bytes &texture); // 256 x 128, from the front left
Bytes g1Logo(const std::string &words, u32 rgb); // 256 x 64
Bytes g1PlantShader(const std::string &texture); // .psm for the far, flat plants of an .esb
struct G1Track { // .tdf
    struct Point {
        float x, z;
    };
    std::vector<Point> centre;
    float startPos[3] = {}, startLook[3] = {}, finishPos[3] = {}, finishLook[3] = {}, finishWidth = 0;
    Bytes data; // the file for ATV Offroad Fury 2
    float width = 0; // at the first point, between the edges; 0: not in the file
    bool load(const Bytes &b);
    void startHeight(float y); // ATV Offroad Fury's file has 0 there; a start far below the ground throws the riders up
  private:
    size_t start = 0; // of the start's values in data
    float scale = 1;
};
// mini-map picture over the square (left, bottom) - (left + size, bottom + size); like: this game's own one
Bytes g1Map(const G1Track &t, const Bytes &like, float &left, float &bottom, float &size);
// Ground heights from an ATV Offroad Fury terrain (.tri): a tree of 16x16 nodes over blocks of 17x17 heights, each LZW packed.
struct G1Terrain {
    bool load(const Bytes &file);
    bool height(float x, float z, float &y); // false: no ground there
  private:
    struct Leaf {
        float blend, scale;
        u16 block;
    };
    struct Block {
        s32 base = 0;
        std::vector<u16> h;
    };
    Bytes b;
    float cell = 3;
    std::vector<u32> offset;
    std::map<u32, Leaf> leaf; // by x << 16 | z in blocks
    std::map<u16, Block> block;
    bool walk(u32 at, u32 x, u32 z, u32 levels);
};
// Enduro waypoints: the same file with room for 50 instead of 25
Bytes g1Waypoints(const Bytes &wpt);
// Fly-by camera before a race (.vub): frames of {look, up, position, field of view}
struct G1Shot {
    float look[3], pos[3];
};
Bytes g1Camera(const std::vector<G1Shot> &frames, float view);
