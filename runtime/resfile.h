// .res archives of both games (ATV Offroad Fury docs\03-data-formats.md): read (version 3, zlib blocks) and write (stored blocks).
#pragma once
#include "ps2rt.h"
#include <string>
#include <vector>

struct ResEntry {
    std::string name;
    std::vector<u8> data;
    bool added = false; // by put()
};
struct ResFile {
    std::vector<ResEntry> files;
    bool load(const std::vector<u8> &b);
    std::vector<u8> save(bool pack = false) const; // pack: zlib blocks, as the game's own archives
    ResEntry *find(const std::string &name); // case does not matter
    void put(const std::string &name, std::vector<u8> data); // replaces or adds
    void drop(const std::string &name);
};