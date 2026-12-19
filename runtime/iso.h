// A disc image (ISO 9660).
#pragma once
#include "ps2rt.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

struct Iso {
    FILE *f = nullptr;
    u32 rootLsn = 0, rootSize = 0;
    std::mutex mx;
    bool open(const std::string &path);
    bool find(const std::string &name, u32 &lsn, u32 &size);
    bool read(u32 lsn, u32 sectors, u8 *dst);
    std::vector<u8> file(const std::string &name); // whole file; empty if it is not there
};
extern Iso g_disc;
void iso_overlay(const std::string &name, std::vector<u8> data); // serve data as that file from now on
typedef std::function<void(u32 at, u32 bytes, u8 *dst)> IsoMaker;
void iso_overlay_made(const std::string &name, u32 size, IsoMaker make); // the same, the bytes made as they are read
void iso_overlay_drop(const std::string &name);
bool iso_overlaid(const std::string &name, u32 &lsn, u32 &size); // is there run-time data under that name?
