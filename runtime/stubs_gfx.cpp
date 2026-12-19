// Not used by ATV: replacement textures (texpack.h).
#include "texpack.h"

void texpack_init(ID3D11Device *) {}
void texpack_request(u64, const u32 *, int, int) {}
bool texpack_take(std::vector<TexDone> &) {
    return false;
}
void texpack_stats(u64 &known, u64 &unknown) {
    known = unknown = 0;
}
