#pragma once
#include <cstring>
#include <type_traits>
class GSArray {
public:
    static_assert(std::is_trivially_copyable<Value>::value,
        "GSArray copies Value via memcpy — see this file's own header "
        "comment. If Value ever stops being trivially copyable (e.g. a "
        "refcounted/owning member comes back), this whole file needs to "
        "go back to placement-new/explicit-destroy per element instead.");

    GSArray() = default;
    GSArray(const GSArray&) = delete;
    GSArray& operator=(const GSArray&) = delete;
    GSArray(GSArray&& o) noexcept { moveFrom(o); }
    GSArray& operator=(GSArray&& o) noexcept {
        if (this != &o) { u::u_free(data_); moveFrom(o); }
        return *this;
    }
    ~GSArray() { u::u_free(data_); }

    size_t size() const { return size_; }
    size_t capacity() const { return capacity_; }
    bool empty() const { return size_ == 0; }

    Value&       operator[](size_t i)       { return data_[i]; }
    const Value& operator[](size_t i) const { return data_[i]; }

    Value*       begin()       { return data_; }
    Value*       end()         { return data_ + size_; }
    const Value* begin() const { return data_; }
    const Value* end()   const { return data_ + size_; }

    void reserve(size_t n) { growTo(n); }

    void push_back(const Value& v) {
        if (size_ == capacity_) growTo(capacity_ ? capacity_ * 2 : 4);
        memcpy(&data_[size_++], &v, sizeof(Value));
    }

    void assign(size_t n, const Value& v) {
        growTo(n);
        for (size_t i = 0; i < n; ++i) memcpy(&data_[i], &v, sizeof(Value));
        size_ = n;
    }

    void resize(size_t n, const Value& v = Value()) {
        if (n > size_) {
            growTo(n);
            for (size_t i = size_; i < n; ++i) memcpy(&data_[i], &v, sizeof(Value));
        }
        size_ = n;
    }

private:
    Value* data_ = nullptr;
    size_t size_ = 0;
    size_t capacity_ = 0;

    void moveFrom(GSArray& o) {
        data_ = o.data_; size_ = o.size_; capacity_ = o.capacity_;
        o.data_ = nullptr; o.size_ = 0; o.capacity_ = 0;
    }
    void growTo(size_t n) {
        if (n <= capacity_) return;
        size_t newCap = capacity_ ? capacity_ : 4;
        while (newCap < n) newCap *= 2;
        Value* nd = (Value*)u::u_malloc(newCap * sizeof(Value));
        if (data_) memcpy(nd, data_, size_ * sizeof(Value));
        u::u_free(data_);
        data_ = nd;
        capacity_ = newCap;
    }
};

