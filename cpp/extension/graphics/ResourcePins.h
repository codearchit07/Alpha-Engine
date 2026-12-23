// extension/graphics/ResourcePins.h — which backend objects live frame plans depend on.
// A BackendResourceId is only a token the backend issued; it is NOT a persistent identity (a backend may recycle ids, and every
// context gets new objects). A pin is therefore scoped to ONE plan lifetime: taken when a plan is sealed, dropped when that plan
// is consumed, discarded or failed. Not thread-safe: used only inside the extension's execution section.
#pragma once
#include <cstdint>
#include <map>
#include "shared/graphics/BackendResourceId.h"

namespace gfx {

class ResourcePins {
public:
    void pin(BackendResourceId id) { ++m_[id]; ++total_; }
    void unpin(BackendResourceId id) {
        auto it = m_.find(id);
        if (it == m_.end()) return;
        --total_;
        if (--it->second == 0) m_.erase(it);
    }
    bool isPinned(BackendResourceId id) const { return m_.find(id) != m_.end(); }
    uint32_t totalPins() const { return total_; }
    uint32_t distinct() const { return uint32_t(m_.size()); }
    void clear() { m_.clear(); total_ = 0; }
private:
    std::map<BackendResourceId, uint32_t> m_;
    uint32_t total_ = 0;
};

}  // namespace gfx
