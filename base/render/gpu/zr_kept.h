/* Objects of the graphics driver that are given back and asked for again with every picture, kept in between
 * (zr_vk_cache.cpp). An object is found by its description, a row of numbers. It belongs to one user at a time, as if it
 * were made for each: take moves it out of the store and give_back into it. What it was made of (an image, a view, a
 * render pass: a kind and its handle) may go away first: drop then names the stored objects made of it, which must go
 * before it, and one still in use is not stored again. Nothing here calls the driver or locks. */
#ifndef ZR_KEPT_H
#define ZR_KEPT_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

class ZrKept {
  public:
    using Key = std::vector<uint64_t>;
    struct Part {
        int kind;
        uint64_t handle;
        bool operator==(const Part &other) const { return kind == other.kind && handle == other.handle; }
    };

    /* most: how many are stored at most; the one that lay there longest goes first. */
    explicit ZrKept(size_t most) : most_(most) {}

    /* A stored object of this description, now in use, or 0. */
    uint64_t take(const Key &key) {
        for (size_t i = stored_.size(); i-- > 0;) {
            if (stored_[i].key != key)
                continue;
            const uint64_t handle = stored_[i].handle;
            used_.emplace(handle, std::move(stored_[i]));
            stored_.erase(stored_.begin() + static_cast<std::ptrdiff_t>(i));
            taken_++;
            return handle;
        }
        return 0;
    }

    /* A new object, in use from now on. */
    void add(uint64_t handle, Key key, std::vector<Part> parts) {
        used_[handle] = Object{handle, std::move(key), std::move(parts), false};
        made_++;
    }

    /* The user is done with an object. Returns those that the driver has to destroy now: the object itself when it was
     * not made here or something it was made of is gone, or the oldest when there are too many. */
    std::vector<uint64_t> give_back(uint64_t handle) {
        const auto at = used_.find(handle);
        if (at == used_.end())
            return {handle};
        Object object = std::move(at->second);
        used_.erase(at);
        if (object.lost || most_ == 0)
            return {handle};
        stored_.push_back(std::move(object));
        if (stored_.size() <= most_)
            return {};
        const uint64_t oldest = stored_.front().handle;
        stored_.erase(stored_.begin());
        return {oldest};
    }

    /* Something that objects are made of goes away. Returns the stored ones made of it, for the driver to destroy first. */
    std::vector<uint64_t> drop(Part part) {
        for (auto &[handle, object] : used_)
            object.lost = object.lost || has(object, part);
        std::vector<uint64_t> gone;
        for (const Object &object : stored_)
            if (has(object, part))
                gone.push_back(object.handle);
        stored_.erase(std::remove_if(stored_.begin(), stored_.end(), [&](const Object &o) { return has(o, part); }),
                      stored_.end());
        return gone;
    }

    /* The device goes away: every stored object, for the driver to destroy. Those in use are their users' own again. */
    std::vector<uint64_t> drain() {
        std::vector<uint64_t> gone;
        for (const Object &object : stored_)
            gone.push_back(object.handle);
        stored_.clear();
        used_.clear();
        return gone;
    }

    uint64_t made() const { return made_; }
    uint64_t taken() const { return taken_; }
    size_t stored() const { return stored_.size(); }

  private:
    struct Object {
        uint64_t handle = 0;
        Key key;
        std::vector<Part> parts;
        bool lost = false; /* something it was made of is gone */
    };
    static bool has(const Object &object, Part part) {
        return std::find(object.parts.begin(), object.parts.end(), part) != object.parts.end();
    }

    size_t most_;
    std::vector<Object> stored_; /* oldest first */
    std::unordered_map<uint64_t, Object> used_;
    uint64_t made_ = 0, taken_ = 0;
};

#endif
