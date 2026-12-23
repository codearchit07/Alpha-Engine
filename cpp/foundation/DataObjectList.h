#pragma once
// DataObjectList.h - the DataObject files of an asset folder ("Weapons/" -> Pistol, Rifle, ...), in their numeric `Order` key
// (then by name). Used by Assets.DataObjectCount/Name<T>() (scripts) and by native UI that must know the list (weapon slots).
#include "foundation/MiniToml.h"
#include "io/FileSystem.h"
#include <algorithm>
#include <map>
#include <string>
#include <vector>

inline const std::vector<std::string>& DataObject_List(const std::string& dirIn) {
    static std::map<std::string, std::vector<std::string>> cache;
    std::string dir = dirIn;
    while (!dir.empty() && dir.back() == '/') dir.pop_back();
    auto it = cache.find(dir);
    if (it != cache.end()) return it->second;
    std::vector<std::string> files;
    std::vector<std::pair<std::pair<double, std::string>, int>> found;
    FileSystem::assetList(dir.c_str(), files);
    for (const std::string& f : files) {
        if (f.size() < 6 || f.compare(f.size() - 5, 5, ".toml") != 0) continue;
        const std::string name = f.substr(0, f.size() - 5);
        double order = 1e9;
        char* buf = nullptr; int sz = 0;
        if (FileSystem::readFile(("res://" + dir + "/" + name + ".toml").c_str(), &buf, &sz)) {
            mtoml::Result r;
            if (mtoml::parse(std::string(buf, (size_t)sz), r)) if (const mj::Value* o = r.root.get("Order")) order = o->num(1e9);
            FileSystem::freeBuffer(buf);
        }
        found.push_back({{order, name}, 0});
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> names;
    for (auto& f : found) names.push_back(f.first.second);
    return cache[dir] = names;
}
